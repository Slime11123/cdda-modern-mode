#include "fp3d_cell_index.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>

#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "cata_tiles.h"
#include "fp3d_gpu_occlusion.h"
#include "fp3d_gpu_presentation.h"
#include "fp3d_gpu_terrain_compute.h"
#include "fp3d_gpu_world_qa.h"
#include "fp3d_iris_layout.h"
#include "fp3d_iris_gpu_program.h"
#include "fp3d_iris_frame.h"
#include "fp3d_iris_targets.h"
#include "fp3d_iris_pack.h"
#include "path_info.h"
#include "fp3d_shaderpacks.h"
#include "fp3d_targeting.h"
#include "options_helpers.h"
#include "weather_type.h"

#ifdef _WIN32
TEST_CASE( "fp3d_iris_resolves_pack_custom_uniform_dependencies", "[iris_custom_uniforms][nogame]" )
{
    using namespace fp3d_iris;
    pack_text pack;
    pack.files["shaders.properties"] =
        "uniform.vec2.pixelSize = vec2(reciprocal, 1 / viewHeight)\n"
        "variable.float.reciprocal = gain / viewWidth\n"
        "variable.float.gain = 2 + 3 * 2\n"
        "uniform.bool.mapped = if(pixelSize.x >= 0.125, !false, false)\n"
        "uniform.int.count = intInput + 1\n"
        "uniform.vec3.math = vec3(fmod(-3, 16), log(2, 8), atan(1))\n"
        "uniform.float.renderNoise = random(2, 3)\n"
        "uniform.float.broken = missingInput\n"
        "uniform.float.cycle = cycle + 1\n";
    const auto properties = inspect_properties( pack );
    REQUIRE( properties.error.empty() );
    uniform_values values{ { "viewWidth", std::vector<float>{ 64.f } },
        { "viewHeight", std::vector<float>{ 32.f } }, { "intInput", std::vector<std::int32_t>{ 3 } } };
    REQUIRE( apply_custom_uniforms( properties, { "mapped", "pixelSize", "count" }, values ).empty() );
    CHECK( std::get<std::vector<float>>( values.at( "pixelSize" ) ) == std::vector<float>{ .125f, .03125f } );
    CHECK( std::get<std::vector<std::uint32_t>>( values.at( "mapped" ) ) == std::vector<std::uint32_t>{ 1 } );
    CHECK( std::get<std::vector<std::int32_t>>( values.at( "count" ) ) == std::vector<std::int32_t>{ 4 } );
    REQUIRE( apply_custom_uniforms( properties, { "math", "renderNoise" }, values ).empty() );
    const auto &math = std::get<std::vector<float>>( values.at( "math" ) );
    CHECK( math[0] == 13.f );
    CHECK( math[1] == Approx( 3.f ) );
    CHECK( math[2] == Approx( std::atan( 1.f ) ) );
    const auto noise = std::get<std::vector<float>>( values.at( "renderNoise" ) ).front();
    CHECK( noise >= 2.f );
    CHECK( noise < 3.f );
    REQUIRE( apply_custom_uniforms( properties, { "renderNoise" }, values ).empty() );
    CHECK( std::get<std::vector<float>>( values.at( "renderNoise" ) ).front() == noise );
    values["frameCounter"] = std::vector<std::int32_t>{ 1 };
    REQUIRE( apply_custom_uniforms( properties, { "renderNoise" }, values ).empty() );
    CHECK_FALSE( std::get<std::vector<float>>( values.at( "renderNoise" ) ).front() == noise );
    CHECK( values.count( "reciprocal" ) == 0 );
    CHECK( apply_custom_uniforms( properties, { "broken" }, values ).find( "missing input missingInput" ) !=
           std::string::npos );
    CHECK( apply_custom_uniforms( properties, { "cycle" }, values ).find( "cyclic" ) != std::string::npos );
}

TEST_CASE( "fp3d_iris_custom_uniform_smoothing_uses_frame_time", "[iris_custom_uniforms][nogame]" )
{
    using namespace fp3d_iris;
    pack_text pack;
    pack.files["shaders.properties"] =
        "uniform.float.transition = smooth(rainStrength, 2, 4)\n"
        "uniform.float.snapped = smooth(12, rainStrength, 0, 0)\n"
        "uniform.float.zinvalid = unknownInput\n";
    const auto properties = inspect_properties( pack );
    REQUIRE( properties.error.empty() );
    uniform_smoothing history;
    const auto step = [&]( float rain, double elapsed ) {
        uniform_values values{ { "rainStrength", std::vector<float>{ rain } } };
        REQUIRE( apply_custom_uniforms( properties, { "transition", "snapped" }, values, &history,
                                        elapsed ).empty() );
        CHECK( std::get<std::vector<float>>( values.at( "snapped" ) ).front() == rain );
        return std::get<std::vector<float>>( values.at( "transition" ) ).front();
    };
    CHECK( step( 0.f, 0 ) == 0.f );
    CHECK( step( 1.f, 0.2 ) == Approx( .5f ) );
    CHECK( step( 0.f, 0.4 ) == Approx( .25f ) );
    const auto before_error = history;
    uniform_values values{ { "rainStrength", std::vector<float>{ 1.f } } };
    CHECK_FALSE( apply_custom_uniforms( properties, { "transition", "zinvalid" }, values, &history,
                                       0.2 ).empty() );
    CHECK( history == before_error );
    history.clear();
    CHECK( step( 1.f, 0 ) == 1.f );
}

TEST_CASE( "fp3d_iris_maps_scene_biome_to_pack_constants", "[iris_custom_uniforms][nogame]" )
{
    using namespace fp3d_iris;
    using climate = fp3d_snapshot::landscape_climate;
    const auto dry = map_scene_biome( { climate::plains, 11.f, 20.f } );
    CHECK( dry.id == biome_constant( "BIOME_DESERT" ).value() );
    CHECK( dry.category == biome_constant( "CAT_DESERT" ).value() );
    CHECK( dry.precipitation == biome_constant( "PPT_NONE" ).value() );
    CHECK( dry.rainfall == Approx( .20f ) );
    const auto river = map_scene_biome( { climate::river, 11.f, 20.f } );
    CHECK( river.category == biome_constant( "CAT_RIVER" ).value() );
    const auto taiga = map_scene_biome( { climate::forest, -5.f, 70.f } );
    CHECK( taiga.id == biome_constant( "BIOME_TAIGA" ).value() );
    CHECK( taiga.precipitation == biome_constant( "PPT_SNOW" ).value() );
    CHECK( map_scene_biome( { climate::underground, 15.f, 80.f } ).category ==
           biome_constant( "CAT_UNDERGROUND" ).value() );
    pack_text pack;
    pack.files["shaders.properties"] =
        "uniform.float.arid = smooth(if(biome_category == CAT_DESERT, 1.0, 0.0), 30, 30)\n";
    fp3d_snapshot::scene_snapshot scene;
    scene.biome = { climate::plains, 11.f, 20.f };
    const auto frame = frame_history{}.prepare( scene, {}, {}, 64, 64, false, {}, 1 );
    REQUIRE( frame );
    auto values = native_frame_uniform_values( *frame );
    uniform_smoothing smoothing;
    REQUIRE( apply_custom_uniforms( inspect_properties( pack ), { "arid" }, values, &smoothing ).empty() );
    CHECK( std::get<std::vector<float>>( values.at( "arid" ) ).front() == 1.f );
}

TEST_CASE( "fp3d_iris_eye_brightness_samples_avatar_storey", "[iris_custom_uniforms][nogame]" )
{
    using namespace fp3d_iris;
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 12, -2, -1 );
    const auto upstairs = scene.origin + tripoint_rel_ms::above;
    const block_light_levels block{ { scene.origin, 10 }, { upstairs, 3 } };
    const block_light_levels sky{ { upstairs, 18 } };
    CHECK( eye_brightness_at( scene.origin, block, sky ) == std::array<int, 2>{ 160, 0 } );
    CHECK( eye_brightness_at( upstairs, block, sky ) == std::array<int, 2>{ 48, 240 } );
    const auto frame = frame_history{}.prepare( scene, {}, {}, 64, 64, true, {}, 1,
                       eye_brightness_at( scene.origin, block, sky ) );
    REQUIRE( frame );
    auto values = native_frame_uniform_values( *frame );
    CHECK( std::get<std::vector<std::int32_t>>( values.at( "eyeBrightness" ) ) ==
           std::vector<std::int32_t>{ 160, 0 } );
    pack_text pack;
    pack.files["shaders.properties"] =
        "uniform.vec2.lightTest = vec2(eyeBrightness.x / 240.0, eyeBrightness.y / 240.0)\n";
    const auto properties = inspect_properties( pack );
    INFO( properties.error );
    REQUIRE( properties.uniform_expressions.count( "lightTest" ) == 1 );
    const auto error = apply_custom_uniforms( properties, { "lightTest" }, values );
    INFO( error );
    REQUIRE( error.empty() );
    REQUIRE( values.count( "lightTest" ) == 1 );
    const auto &light = std::get<std::vector<float>>( values.at( "lightTest" ) );
    CHECK( light[0] == Approx( 2.f / 3.f ) );
    CHECK( light[1] == 0.f );
}

TEST_CASE( "fp3d_iris_celestial_uniforms_follow_native_calendar", "[iris_custom_uniforms][nogame]" )
{
    using namespace fp3d_iris;
    const auto day = calendar::turn_zero + 3_days + 12_hours;
    const auto dawn = sunrise( day );
    const auto dusk = sunset( day );
    const auto next_dawn = sunrise( day + 1_days );
    REQUIRE( dawn < dusk );
    REQUIRE( dusk < next_dawn );
    CHECK( read_world_clock( dawn ).sun_angle == 0.f );
    CHECK( read_world_clock( dawn + ( dusk - dawn ) / 2 ).sun_angle == Approx( .25f ).margin( .001f ) );
    CHECK( read_world_clock( dusk ).sun_angle == .5f );
    const auto night = dusk + ( next_dawn - dusk ) / 2;
    const auto clock = read_world_clock( night );
    CHECK( clock.sun_angle == Approx( .75f ).margin( .001f ) );
    CHECK( clock.moon_phase == ( static_cast<int>( get_moon_phase( night ) ) + 4 ) % MOON_PHASE_MAX );
    fp3d_snapshot::scene_snapshot scene;
    scene.sky.sun_y = -1.f;
    const fp3d_gpu_camera_math::matrix4 clip{ { 1, 0, 0, 0, 0, 1, 0, 0,
                                               0, 0, 1, 0, 0, 0, 0, 1 } };
    const auto frame = frame_history{}.prepare( scene, {}, clip, 64, 64, false, clock, 1 );
    REQUIRE( frame );
    const auto values = fp3d_gpu_world_qa::iris_scene_uniforms( *frame, fp3d_camera::near_clip,
                        fp3d_camera::far_clip );
    CHECK( std::get<std::vector<float>>( values.at( "shadowAngle" ) )[0] ==
           Approx( .25f ).margin( .001f ) );
    REQUIRE( values.count( "upPosition" ) == 1 );
    const auto &up = std::get<std::vector<float>>( values.at( "upPosition" ) );
    CHECK( std::hypot( up[0], up[1], up[2] ) == Approx( 100.f ) );
}

TEST_CASE( "fp3d_iris_atmosphere_uniforms_follow_native_weather", "[iris_custom_uniforms][nogame]" )
{
    using namespace fp3d_iris;
    fp3d_snapshot::scene_snapshot scene;
    scene.sky.daylight = 1.f;
    scene.weather.fog_end = 60.f;
    const auto clear = frame_history{}.prepare( scene, {}, {}, 64, 64, false, {}, 1 );
    const auto flashed = frame_history{}.prepare( scene, {}, {}, 64, 64, false, {}, 1, {}, 1.f );
    REQUIRE( clear );
    REQUIRE( flashed );
    CHECK( std::get<std::vector<float>>( native_frame_uniform_values( *clear ).at(
                           "cata_iris_plant_wind" ) ) == std::vector<float>{ 0.f, 0.f } );
    const weather_type dry_weather;
    for( const int direction : { 0, 90, 180, 270 } ) {
        scene.weather = fp3d_weather::sample( dry_weather, 40, direction, false, true );
        const auto windy = frame_history{}.prepare( scene, {}, {}, 64, 64, false, {}, 1 );
        REQUIRE( windy );
        const auto uniforms = native_frame_uniform_values( *windy );
        const auto &wind = std::get<std::vector<float>>( uniforms.at( "cata_iris_plant_wind" ) );
        CHECK( std::hypot( wind[0], wind[1] ) == Approx( 1.4f ) );
        CHECK( wind[0] == Approx( direction == 90 ? -1.4f : direction == 270 ? 1.4f : 0.f ).margin( .001f ) );
        CHECK( wind[1] == Approx( direction == 0 ? 1.4f : direction == 180 ? -1.4f : 0.f ).margin( .001f ) );
    }
    CHECK( clear->sky_color[0] < clear->sky_color[2] );
    CHECK( flashed->sky_color[0] > clear->sky_color[0] );
    CHECK( flashed->sky_color[0] == flashed->sky_color[1] );
    CHECK( flashed->sky_color[1] == flashed->sky_color[2] );
    CHECK( flashed->fog_distance == 60.f );
    CHECK( flashed->fog_start == 8.f );
    CHECK( flashed->fog_color[0] > clear->fog_color[0] );
    pack_text pack;
    pack.files["shaders.properties"] =
        "uniform.float.flashTest = if(equals(skyColor.r, skyColor.g, 0.01) && skyColor.r > 0.3, 1.0, 0.0)\n"
        "uniform.float.boltVisible = lightningBoltPosition.w\n";
    const auto properties = inspect_properties( pack );
    auto values = native_frame_uniform_values( *flashed );
    REQUIRE( apply_custom_uniforms( properties, { "flashTest", "boltVisible" }, values ).empty() );
    CHECK( std::get<std::vector<float>>( values.at( "flashTest" ) )[0] == 1.f );
    CHECK( std::get<std::vector<float>>( values.at( "boltVisible" ) )[0] == 0.f );
}

TEST_CASE( "fp3d_iris_player_uniforms_preserve_vision_and_held_light", "[iris_custom_uniforms][nogame]" )
{
    using namespace fp3d_iris;
    fp3d_snapshot::scene_snapshot scene;
    scene.player_darkness = true;
    scene.player_night_vision = .45f;
    scene.held_light = 30;
    const auto frame = frame_history{}.prepare( scene, {}, {}, 64, 64, false, {}, 1 );
    REQUIRE( frame );
    const auto values = native_frame_uniform_values( *frame );
    CHECK( std::get<std::vector<float>>( values.at( "blindness" ) )[0] == 0.f );
    CHECK( std::get<std::vector<float>>( values.at( "darknessFactor" ) )[0] == 1.f );
    CHECK( std::get<std::vector<float>>( values.at( "nightVision" ) )[0] == Approx( .45f ) );
    CHECK( std::get<std::vector<std::int32_t>>( values.at( "heldBlockLightValue" ) )[0] == 15 );
    CHECK( std::get<std::vector<std::int32_t>>( values.at( "heldBlockLightValue2" ) )[0] == 0 );
    CHECK( std::get<std::vector<float>>( values.at( "relativeEyePosition" ) ) == std::vector<float>{ 0, 0, 0 } );
    CHECK( values.at( "eyePosition" ) == values.at( "cameraPosition" ) );
    const auto overhead = frame_history{}.prepare( scene, { 0, 0, { 5, -2, 11 } },
                          {}, 64, 64, true, {}, 1 );
    REQUIRE( overhead );
    const auto overhead_values = native_frame_uniform_values( *overhead );
    CHECK( std::get<std::vector<float>>( overhead_values.at( "relativeEyePosition" ) ) ==
           std::vector<float>{ 5, 11.f - fp3d_camera::eye_height, -2 } );
    const auto &player_eye = std::get<std::vector<float>>( overhead_values.at( "eyePosition" ) );
    const auto &camera = std::get<std::vector<float>>( overhead_values.at( "cameraPosition" ) );
    CHECK( player_eye[0] == Approx( camera[0] - 5.f ) );
    CHECK( player_eye[1] == Approx( camera[1] - 11.f + fp3d_camera::eye_height ) );
    CHECK( player_eye[2] == Approx( camera[2] + 2.f ) );
    scene.player_blind = true;
    const auto blind = frame_history{}.prepare( scene, {}, {}, 64, 64, false, {}, 1 );
    REQUIRE( blind );
    const auto blind_values = native_frame_uniform_values( *blind );
    CHECK( std::get<std::vector<float>>( blind_values.at( "blindness" ) )[0] == 1.f );
    CHECK( std::get<std::vector<float>>( blind_values.at( "nightVision" ) )[0] == 0.f );
}

TEST_CASE( "fp3d_iris_tangent_follows_final_model_uv", "[fp3d][iris][materials]" )
{
    fp3d_geometry::mesh model;
    model.vertices = {
        { { 1, 2, 3 }, { 1, 0, 0 }, { 0, 0 } },
        { { 1, 3, 4 }, { 1, 0, 0 }, { 1, 0 } },
        { { 1, 3, 2 }, { 1, 0, 0 }, { 0, 1 } }
    };
    model.indices = { 0, 1, 2 };
    // U follows the diagonal in the final YZ plane. V is aligned to T x N.
    CHECK( fp3d_iris::packed_mesh_tangents( model ) ==
           std::vector<std::uint32_t>( 3, 0x7f5a5a00u ) );
    model.vertices[2].uv[1] = -1.f;
    CHECK( fp3d_iris::packed_mesh_tangents( model ) ==
           std::vector<std::uint32_t>( 3, 0x815a5a00u ) );
    model.vertices[2].uv = model.vertices[1].uv;
    CHECK( fp3d_iris::packed_mesh_tangents( model ) == std::vector<std::uint32_t>( 3, 0u ) );
}

TEST_CASE( "fp3d_iris_draw_uniforms_preserve_changes_in_draw_order", "[fp3d][iris]" )
{
    fp3d_iris::draw_uniforms uniforms;
    const std::vector<std::uint8_t> near( 16, 0 );
    const std::vector<std::uint8_t> far( 16, 1 );
    uniforms.append( near );
    uniforms.repeat_last( 2 );
    uniforms.append( far );
    uniforms.append( far );
    uniforms.append( near );
    REQUIRE( uniforms.size() == 6 );
    REQUIRE( uniforms.changes().size() == 3 );
    CHECK( uniforms.changes()[0].first_draw == 0 );
    CHECK( uniforms.changes()[1].first_draw == 3 );
    CHECK( uniforms.changes()[2].first_draw == 5 );
    for( size_t i = 0; i < uniforms.size(); ++i ) {
        CHECK( uniforms[i] == ( i == 3 || i == 4 ? far : near ) );
    }
    uniforms.clear();
    CHECK( uniforms.empty() );
    CHECK( uniforms.changes().empty() );
}

TEST_CASE( "fp3d_iris_indirect_runs_preserve_draw_boundaries", "[fp3d][iris]" )
{
    fp3d_gpu::indexed_mesh mesh, other_mesh;
    fp3d_gpu::upload_buffer buffer_identity;
    auto *commands = reinterpret_cast<SDL_GPUBuffer *>( &buffer_identity );
    fp3d_iris::graphics_stage stage;
    for( Uint32 index : { 2u, 3u, 4u, 5u, 7u, 8u, 9u, SDL_MAX_UINT32 } ) {
        stage.draws.emplace_back( &mesh, 0, 6, index, 1, nullptr );
        stage.draws.back().indirect_index = index;
    }
    CHECK( stage.indexed_run_end( 0, stage.draws.size() ) == 1 );
    stage.indexed_commands = commands;
    stage.draws[5].mesh = &other_mesh;
    stage.draws[6].instance_light = commands;
    CHECK( stage.indexed_run_end( 0, 2 ) == 2 );
    CHECK( stage.indexed_run_end( 2, stage.draws.size() ) == 4 );
    CHECK( stage.indexed_run_end( 4, stage.draws.size() ) == 5 );
    stage.draws[5].mesh = &mesh;
    CHECK( stage.indexed_run_end( 4, stage.draws.size() ) == 6 );
    CHECK( stage.indexed_run_end( 6, stage.draws.size() ) == 7 );
    CHECK( stage.indexed_run_end( 7, stage.draws.size() ) == 8 );
    stage.draw_textures[2].emplace( 0, SDL_GPUTextureSamplerBinding{} );
    CHECK( stage.indexed_run_end( 0, stage.draws.size() ) == 2 );
    CHECK( stage.indexed_run_end( 2, stage.draws.size() ) == 3 );
    stage.draw_textures.clear();
    stage.draws[1].use_tangents = true;
    CHECK( stage.indexed_run_end( 0, 2 ) == 1 );

    CHECK_FALSE( stage.uses_indirect_run( 0, 1 ) );
    CHECK( stage.uses_indirect_run( 2, 4 ) );
    stage.indexed_commands_filtered = true;
    CHECK( stage.uses_indirect_run( 0, 1 ) );
    CHECK_FALSE( stage.uses_indirect_run( 7, 8 ) );
    stage.indexed_commands = nullptr;
    CHECK_FALSE( stage.uses_indirect_run( 0, 1 ) );
}

static void check_photon_terrain_tint( SDL_GPUDevice *device, const fp3d_iris::scene_post &graph,
                                       std::uint64_t revision, bool test_pbr = false )
{
    using namespace fp3d_gpu_world_qa;
    REQUIRE_FALSE( graph.terrain_program( true ).empty() );
    constexpr Uint32 extent = 64;
    std::unique_ptr<SDL_Renderer, decltype( &SDL_DestroyRenderer )> renderer(
        SDL_CreateGPURenderer( device, nullptr ), SDL_DestroyRenderer );
    REQUIRE( renderer );
    fp3d_gpu::scene_target target;
    REQUIRE( target.initialize( renderer.get(), extent, extent, true ) );
    auto atlas = fp3d_iris::create_graph_texture( device, { target.color_format(), 1, 1 },
                 SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER );
    REQUIRE( atlas );

    prepared_world world;
    fp3d_geometry::quad_mesh_sink sink( world.geometry );
    const fp3d_materials::uv_rect uv{ 0.f, 0.f, 1.f, 1.f };
    fp3d_geometry::floor_face( sink, 0.f, 0.f, 0.f, uv, 1.f );
    if( test_pbr ) {
        fp3d_geometry::floor_face( sink, 1000.f, 0.f, 0.f, uv, 1.f );
    }
    world.instances.resize( 1 );
    world.batches = { { 0, 6, 0, 1, false, false, false, 10046, true } };
    world.opaque_batches = 1;
    fp3d_gpu::indexed_mesh mesh, mirrored_mesh;
    REQUIRE( mesh.initialize( device, world.geometry, graph.uses_mesh_tangents() ) );
    fp3d_gpu::upload_buffer instances, light, repeated_commands;
    resources native( device );
    native.vs = shader( device, fp3d_gpu_shader_bytes::base_vertex,
                        sizeof( fp3d_gpu_shader_bytes::base_vertex ), true, 1, 0 );
    native.fs = shader( device, fp3d_gpu_shader_bytes::base_fragment,
                        sizeof( fp3d_gpu_shader_bytes::base_fragment ), false, 1, 6 );
    REQUIRE( initialize_scene_pipelines( native.pipelines, device, native.vs, native.fs ) );
    REQUIRE( stage_draws( device, world, native.draw_commands ) );

    fp3d_snapshot::scene_snapshot scene;
    scene.sky.sun_y = scene.sky.daylight = 1.f;
    scene.sky.visible = true;
    fp3d_gpu_camera_math::camera camera;
    camera.pitch_degrees = 60.f;
    camera.eye_height = 2.f;
    camera.eye_south = 1.5f;
    camera.near_clip = fp3d_camera::near_clip;
    camera.far_clip = fp3d_camera::far_clip;
    const auto clip = fp3d_gpu_camera_math::clip_from_world( camera );
    REQUIRE( clip );
    world.camera = *clip;
    const fp3d_camera::pose pose{ camera.yaw_degrees, camera.pitch_degrees,
                                { camera.eye_east, camera.eye_height, camera.eye_south } };
    const auto frame = fp3d_iris::frame_history{}.prepare( scene, pose, *clip, extent, extent, true,
                       fp3d_iris::read_world_clock( calendar::turn_zero + 12_hours ), revision, { 0, 240 } );
    REQUIRE( frame );
    auto values = iris_scene_uniforms( *frame, camera.near_clip, camera.far_clip );
    values.merge( iris_shadow_uniforms( fp3d_gpu_camera_math::sun_shadow_clip_from_world(
                     { 0.f, 1.f, 0.f }, {}, 96.f, graph.shadow_resolution() ), pose.eye ) );

    const SDL_GPUTransferBufferCreateInfo size{ SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, 32, 0 };
    const auto release = [device]( SDL_GPUTransferBuffer *buffer ) {
        SDL_ReleaseGPUTransferBuffer( device, buffer );
    };
    std::unique_ptr<SDL_GPUTransferBuffer, decltype( release )> readback(
        SDL_CreateGPUTransferBuffer( device, &size ), release );
    REQUIRE( readback );
    fp3d_iris::scene_post::frame_slot slot;
    std::array<int, 10> final_totals{};
    std::array<Uint16, 10> packed_colors{};
    const std::array tints{ occluded_terrain_tint, occluded_terrain_tint, visible_terrain_tint,
                            visible_terrain_tint, visible_terrain_tint, visible_terrain_tint, visible_terrain_tint,
                            visible_terrain_tint, visible_terrain_tint, visible_terrain_tint };
    fp3d_gpu::pbr_atlas normals( fp3d_gpu::pbr_atlas::encoding::lab_normals );
    fp3d_gpu::pbr_atlas specular( fp3d_gpu::pbr_atlas::encoding::lab_specular );
    std::uint16_t neutral_normal = 0;
    if( test_pbr ) {
        REQUIRE( graph.uses_pbr_atlases()[0] );
        REQUIRE( graph.uses_pbr_atlases()[1] );
        REQUIRE( graph.uses_mesh_tangents() );
        auto mirrored = world.geometry;
        for( auto &vertex : mirrored.vertices ) {
            vertex.uv[0] = 1.f - vertex.uv[0];
        }
        REQUIRE( mirrored_mesh.initialize( device, mirrored, true ) );
        fp3d_material_aux::maps tile;
        tile.width = tile.height = 64;
        for( unsigned i = 0; i < 64 * 64; ++i ) {
            tile.normal_rgba.insert( tile.normal_rgba.end(), { 160, 127, 250, 255 } );
            tile.orm_rgba.insert( tile.orm_rgba.end(), { 255, 64, 179, 255 } );
        }
        REQUIRE( normals.stage( device, 1, { { 0, &tile } } ) );
        REQUIRE( specular.stage( device, 1, { { 0, &tile } } ) );
        auto *command = SDL_AcquireGPUCommandBuffer( device );
        REQUIRE( command );
        REQUIRE( normals.record_clear( command ) );
        REQUIRE( specular.record_clear( command ) );
        auto *copy = SDL_BeginGPUCopyPass( command );
        REQUIRE( copy );
        normals.record( copy );
        specular.record( copy );
        SDL_EndGPUCopyPass( copy );
        REQUIRE( SDL_SubmitGPUCommandBuffer( command ) );
        REQUIRE( SDL_WaitForGPUIdle( device ) );
        normals.submitted();
        specular.submitted();
        // Sample inside the uploaded tile, using the same UV for all variants.
        world.instances[0].uv_rect = { 0.f, 0.f, 1.f / 32.f, 1.f / 32.f };
    }
    for( size_t index = 0; index < ( test_pbr ? tints.size() : 5 ); ++index ) {
        CAPTURE( index );
        const bool native_only = index == 3 || index == 4;
        const bool vehicle = index >= 8;
        const bool vehicle_cutout = index == 9;
        const float tint = tints[index];
        world.instances[0].tint = { tint, tint, tint, 1.f };
        world.batches[0].iris_terrain_material = 10046;
        world.batches[0].iris_overhead_occluded = index == 1;
        const auto vehicle_origin = scene.origin + tripoint_rel_ms( 2, 3, 1 );
        fp3d_iris::block_light_levels block;
        fp3d_iris::block_light_levels sky{ { scene.origin, 15 } };
        if( vehicle ) {
            const auto program = graph.model_program( iris_caster::entity );
            REQUIRE( program == "gbuffers_entities" );
            world.batches[0].iris_terrain_material.reset();
            world.batches[0].iris_model_id = -1;
            world.batches[0].shadow_caster = iris_caster::entity;
            world.iris_vehicle_instances.insert_or_assign( 0,
                    prepared_world::iris_vehicle_instance{ vehicle_origin, vehicle_cutout ? .9f : .5f } );
            block.emplace( vehicle_origin, 8 );
            sky.emplace( vehicle_origin, 15 );
        }
        REQUIRE( stage_instances( device, world.instances, instances, false ) );
        assign_iris_terrain_lights( world, scene.origin, block, sky );
        REQUIRE( world.iris_terrain_lights[0].size() == 1 );
        CHECK( ( world.iris_terrain_lights[0][0] & 0xffu ) == ( vehicle ? 0xf8u : 0xf0u ) );
        CHECK( ( ( world.iris_terrain_lights[0][0] >> 8 ) != 0u ) == ( index == 1 ) );
        REQUIRE( stage_iris_terrain_lights( device, world.iris_terrain_lights[0], light ) );
        if( native_only ) {
            world.batches[0].iris_terrain_material.reset();
        }
        constexpr unsigned repeated_draws = 512;
        const bool repeat = test_pbr && index == 8;
        prepared_world repeated_world;
        if( repeat ) {
            repeated_world = world;
            auto hidden = world.batches.front();
            hidden.first_index += 6;
            repeated_world.batches.assign( repeated_draws, hidden );
            repeated_world.batches.back() = world.batches.front();
            repeated_world.opaque_batches = repeated_draws;
            REQUIRE( stage_draws( device, repeated_world, repeated_commands ) );
        }
        const bool mirrored = index == 7;
        const world_meshes meshes{ mirrored ? mirrored_mesh : mesh, nullptr, {}, instances.get() };
        auto *command = SDL_AcquireGPUCommandBuffer( device );
        REQUIRE( command );
        auto *upload = SDL_BeginGPUCopyPass( command );
        REQUIRE( upload );
        if( index == 0 ) {
            REQUIRE( mesh.record( upload ) );
            REQUIRE( native.draw_commands.record( upload ) );
        }
        if( mirrored ) {
            REQUIRE( mirrored_mesh.record( upload ) );
        }
        if( repeat ) {
            REQUIRE( repeated_commands.record( upload ) );
        }
        REQUIRE( instances.record( upload ) );
        REQUIRE( light.record_delta( upload ) );
        SDL_EndGPUCopyPass( upload );
        SDL_GPUColorTargetInfo color{};
        color.clear_color = { .8f, .8f, .8f, vehicle ? .7f : 1.f };
        color.load_op = SDL_GPU_LOADOP_CLEAR;
        color.store_op = SDL_GPU_STOREOP_STORE;
        color.texture = atlas.get();
        auto *clear = SDL_BeginGPURenderPass( command, &color, 1, nullptr );
        REQUIRE( clear );
        SDL_EndGPURenderPass( clear );
        REQUIRE( record_world( command, target, world, atlas.get(), native.pipelines, meshes,
                               instances.get(), native.draw_commands.get(), {}, nullptr, true,
                               nullptr, nullptr, nullptr, nullptr, true, {}, &graph ) );
        const auto download = [&]( SDL_GPUTexture *texture, Uint32 offset ) {
            SDL_GPUTextureRegion src{};
            src.texture = texture;
            src.x = src.y = extent / 2;
            src.w = src.h = src.d = 1;
            const SDL_GPUTextureTransferInfo dst{ readback.get(), offset, 1, 1 };
            auto *copy = SDL_BeginGPUCopyPass( command );
            REQUIRE( copy );
            SDL_DownloadFromGPUTexture( copy, &src, &dst );
            SDL_EndGPUCopyPass( copy );
        };
        download( target.native_color(), 12 );
        download( target.depth(), 16 );
        const auto bind_opaque = [&]( std::string_view name, const fp3d_iris::shader_layout &vertex,
        const fp3d_iris::shader_layout &fragment, const fp3d_iris::uniform_values &uniforms,
        fp3d_iris::graphics_stage &stage ) {
            const bool repeated_stage = repeat && name == graph.model_program( iris_caster::entity );
            if( repeated_stage ) {
                stage.indexed_commands = repeated_commands.get();
            }
            const auto result = bind_iris_opaque_draws( repeated_stage ? repeated_world : world,
                                meshes, vertex, fragment, uniforms, stage,
                                { light.get(), nullptr }, graph, name );
            INFO( result.error );
            REQUIRE( result.error.empty() );
            REQUIRE( result.missing.empty() );
            if( repeated_stage ) {
                REQUIRE( stage.draws.size() == repeated_draws );
                REQUIRE( stage.indexed_run_end( 0, stage.draws.size() ) == repeated_draws );
                CHECK( stage.draw_vertex_constants.size() == repeated_draws );
                CHECK( stage.draw_fragment_constants.size() == repeated_draws );
                CHECK( stage.draw_vertex_constants.changes().size() == 1 );
                CHECK( stage.draw_fragment_constants.changes().size() == 1 );
                WARN( "Photon original entity program: " << repeated_draws <<
                      " commands in one indirect submission; only the last command covers the readback pixel" );
            }
            return true;
        };
        bool captured = false;
        bool captured_deferred = false;
        const auto observe = [&]( const fp3d_iris::graph_pass &pass, const fp3d_iris::pack_graph_images &images ) {
            if( pass.program == ( vehicle ? graph.model_program( iris_caster::entity ) :
                                  graph.terrain_program( true ) ) ) {
                const auto output = std::find_if( pass.writes.begin(), pass.writes.end(),
                []( const std::string &name ) { return name.find( "colortex1:" ) == 0; } );
                REQUIRE( output != pass.writes.end() );
                REQUIRE( images.specs.at( *output ).format == SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM );
                download( images.textures.images().at( *output ), 0 );
                if( test_pbr ) {
                    const auto surface = std::find_if( pass.writes.begin(), pass.writes.end(),
                    []( const std::string &name ) { return name.find( "colortex2:" ) == 0; } );
                    REQUIRE( surface != pass.writes.end() );
                    REQUIRE( images.specs.at( *surface ).format == SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM );
                    download( images.textures.images().at( *surface ), 24 );
                }
                captured = true;
            }
            if( pass.program == "deferred4" ) {
                const auto output = std::find_if( pass.writes.begin(), pass.writes.end(),
                []( const std::string &name ) { return name.find( "colortex0:" ) == 0; } );
                REQUIRE( output != pass.writes.end() );
                REQUIRE( images.specs.at( *output ).format == SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT );
                download( images.textures.images().at( *output ), 20 );
                captured_deferred = true;
            }
            return true;
        };
        const auto empty = []( auto &&... ) { return true; };
        bool restored = false;
        fp3d_gpu::textured_pipeline native_replay;
        fp3d_iris::scene_post::water_overlays restore;
        if( index == 4 ) {
            restore = [&]( SDL_GPUTexture *color_target, SDL_GPUTexture *depth_target,
            SDL_GPUTextureFormat format ) {
                restored = true;
                REQUIRE( initialize_opaque_replay( device, native_replay, format ) );
                return record_world( command, target, world, atlas.get(), native.pipelines, meshes,
                                     instances.get(), native.draw_commands.get(), {}, nullptr, true,
                                     nullptr, nullptr, nullptr, nullptr, true,
                                     { color_target, depth_target, nullptr, nullptr, false, &native_replay },
                                     &graph );
            };
        }
        const fp3d_iris::graph_image_spec pbr_spec{ SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 2048, 2048 };
        const std::array<fp3d_iris::borrowed_graph_image, 2> pbr{
            fp3d_iris::borrowed_graph_image{ index >= 5 ? normals.texture() : nullptr, pbr_spec },
            fp3d_iris::borrowed_graph_image{ index >= 6 ? specular.texture() : nullptr, pbr_spec }
        };
        REQUIRE( graph.record( command, target, slot, 1.f, values,
                               { atlas.get(), { target.color_format(), 1, 1 } },
                               empty, {}, {}, bind_opaque, empty, nullptr, false, observe, restore, pbr ) );
        REQUIRE( captured );
        REQUIRE( captured_deferred );
        CHECK( restored == ( index == 4 ) );
        download( target.native_color(), 8 );
        auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence( command );
        REQUIRE( fence );
        const bool finished = SDL_WaitForGPUFences( device, true, &fence, 1 );
        SDL_ReleaseGPUFence( device, fence );
        REQUIRE( finished );
        const auto *bytes = static_cast<const Uint8 *>( SDL_MapGPUTransferBuffer( device, readback.get(), false ) );
        REQUIRE( bytes );
        std::array<Uint16, 4> gbuffer{};
        std::memcpy( gbuffer.data(), bytes, 8 );
        if( test_pbr && index >= 2 && !native_only ) {
            std::array<Uint16, 4> material{};
            std::memcpy( material.data(), bytes + 24, sizeof( material ) );
            WARN( "Iris PBR normal=" << material[0] << "," << material[1] <<
                  " specular RG=" << material[2] << " BA=" << material[3] );
            if( index == 2 ) {
                neutral_normal = material[0];
            } else if( !vehicle_cutout ) {
                CHECK( ( material[0] > neutral_normal ) == !mirrored );
            }
            CHECK( material[2] == ( index >= 6 && !vehicle_cutout ? 65407u : 0u ) );
            CHECK( material[3] == 0u );
        }
        float native_depth = 0.f;
        Uint32 deferred = 0;
        std::memcpy( &native_depth, bytes + 16, sizeof( native_depth ) );
        std::memcpy( &deferred, bytes + 20, sizeof( deferred ) );
        const int native_total = bytes[12] + bytes[13] + bytes[14];
        final_totals[index] = bytes[8] + bytes[9] + bytes[10];
        packed_colors[index] = gbuffer[0];
        if( native_only ) {
            CHECK( native_total > 100 );
            CHECK( native_depth > 0.f );
            CHECK( native_depth < 1.f );
            CHECK( gbuffer[0] == 0u );
            CHECK( gbuffer[3] == 0u );
        } else if( vehicle_cutout ) {
            CHECK( gbuffer[0] == 0u );
            CHECK( gbuffer[3] == 0u );
        } else {
            CHECK( native_depth == 1.f );
            CHECK( ( gbuffer[3] >> 8 ) == 255u );
            if( vehicle ) {
                CHECK( ( gbuffer[3] & 0xffu ) == 136u );
            }
        }
        WARN( "Iris terrain tint " << tint << " corrected=" << world.batches[0].iris_overhead_occluded <<
              " native RGB sum=" << native_total << " native depth=" << native_depth <<
              " deferred HDR bits=" << deferred << ": G-buffer color=" << gbuffer[0] << "," << gbuffer[1] <<
              " light=" << gbuffer[3] << "; final RGB sum=" << final_totals[index] );
        SDL_UnmapGPUTransferBuffer( device, readback.get() );
        light.commit_delta();
    }
    CHECK( packed_colors[0] < packed_colors[1] );
    CHECK( packed_colors[1] < packed_colors[2] );
    CHECK( final_totals[0] < final_totals[1] );
    CHECK( final_totals[1] < final_totals[2] );
    CHECK( final_totals[3] < final_totals[4] );
}

static void capture_iris_sky_motion( SDL_GPUDevice *device, const fp3d_iris::scene_post &graph,
                                    const fp3d_shaderpacks::iris_compile_state &compiled,
                                    const char *directory )
{
    using namespace fp3d_gpu_world_qa;
    const bool fast = std::getenv( "CATA_IRIS_TEST_SKY_MOTION_FAST" ) != nullptr;
    const Uint32 width = fast ? 1280 : 512;
    const Uint32 height = fast ? 680 : 288;
    std::unique_ptr<SDL_Renderer, decltype( &SDL_DestroyRenderer )> renderer(
        SDL_CreateGPURenderer( device, nullptr ), SDL_DestroyRenderer );
    REQUIRE( renderer );
    resources gpu( device );
    REQUIRE( gpu.target->initialize( renderer.get(), width, height, true ) );
    const char *sky_input = std::getenv( "CATA_IRIS_TEST_NATIVE_SKY" );
    const bool respect_pack = sky_input && std::string_view( sky_input ) == "declared";
    fp3d_gpu::sky_pipeline native_sky;
    if( sky_input ) {
        gpu.vs = shader( device, fp3d_gpu_shader_bytes::sky_vertex,
                         sizeof( fp3d_gpu_shader_bytes::sky_vertex ), true, 1, 0 );
        gpu.fs = shader( device, fp3d_gpu_shader_bytes::sky_fragment,
                         sizeof( fp3d_gpu_shader_bytes::sky_fragment ), false, 1, 0 );
        REQUIRE( native_sky.initialize( device, gpu.vs, gpu.fs ) );
    }
    auto atlas = fp3d_iris::create_graph_texture( device, { gpu.target->color_format(), 1, 1 },
                 SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER );
    REQUIRE( atlas );
    const Uint32 frame_bytes = width * height * 4;
    constexpr Uint32 captured_stages = 12;
    const SDL_GPUTransferBufferCreateInfo size{ SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD,
                                               frame_bytes * ( captured_stages + 6 ), 0 };
    gpu.readback = SDL_CreateGPUTransferBuffer( device, &size );
    REQUIRE( gpu.readback );

    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 29, 48, 0 );
    scene.sky.sun_x = .65f;
    scene.sky.sun_y = .35f;
    scene.sky.sun_z = .67f;
    if( sky_input ) {
        scene.sky.sun_x = .48f;
        scene.sky.sun_y = .36f;
        scene.sky.sun_z = -.80f;
    }
    if( std::getenv( "CATA_IRIS_TEST_CITY_SUN" ) ) {
        scene.sky.sun_x = .657651f;
        scene.sky.sun_y = .728333f;
        scene.sky.sun_z = .192423f;
    }
    scene.sky.daylight = 1.f;
    scene.sky.visible = true;
    scene.weather.outdoors = true;
    scene.weather.clouds = .45f;
    fp3d_gpu_camera_math::camera camera;
    camera.aspect = static_cast<float>( width ) / height;
    camera.eye_height = fp3d_camera::eye_height;
    camera.near_clip = fp3d_camera::near_clip;
    camera.far_clip = fp3d_camera::far_clip;
    const auto clock = fp3d_iris::read_world_clock( calendar::turn_zero + 61_days + 9_hours );
    fp3d_iris::frame_history history;
    std::array<fp3d_iris::scene_post::frame_slot, 2> slots;
    constexpr unsigned warmup = 20;
    const bool fresh_motion = std::getenv( "CATA_IRIS_TEST_SKY_MOTION_FRESH" ) != nullptr;
    const char *history_attachment = std::getenv( "CATA_IRIS_TEST_SKY_HISTORY_ATTACHMENT" );
    std::string history_output;
    SDL_FColor history_clear{};
    if( history_attachment ) {
        const std::string_view name( history_attachment );
        REQUIRE( ( name == "color" || name == "age" || name == "depth" ) );
        const char *initial = name == "color" ? "colortex11:0" :
                              name == "age" ? "colortex12:0" : "colortex14:0";
        const auto output = graph.history_attachments().find( initial );
        REQUIRE( output != graph.history_attachments().end() );
        history_output = output->second;
        history_clear = name == "color" ? SDL_FColor{ 0, 0, 0, 1 } :
                        name == "age" ? SDL_FColor{ 65504.f, 0, 0, 1 } : SDL_FColor{};
    }
    constexpr std::array standard_motion{
        std::array{ 22.f, -6.f }, std::array{ 27.f, -9.f }, std::array{ 34.f, -12.f },
        std::array{ 41.f, -15.f }, std::array{ 48.f, -15.f }, std::array{ 41.f, -11.f },
        std::array{ 36.f, -6.f }, std::array{ 31.f, 0.f }, std::array{ 31.f, 0.f }
    };
    constexpr std::array fast_motion{
        std::array{ 31.f, -15.f }, std::array{ 16.f, -20.f }, std::array{ 10.f, -23.f },
        std::array{ 31.f, -22.f }, std::array{ 41.f, -16.f }, std::array{ 48.f, -28.f },
        std::array{ 48.f, -28.f }, std::array{ 48.f, -28.f }, std::array{ 31.f, -22.f }
    };
    const auto &motion = fast ? fast_motion : standard_motion;
    const scene_pipelines pipelines;
    prepared_world sky_only;
    const world_meshes meshes{ gpu.mesh };
    const auto empty = []( auto &&... ) { return true; };
    for( unsigned index = 0; index < warmup + motion.size(); ++index ) {
        CAPTURE( index );
        const auto &angle = motion[index < warmup ? 0 : index - warmup];
        camera.yaw_degrees = angle[0];
        camera.pitch_degrees = angle[1];
        if( index == warmup + motion.size() - 1 ) {
            scene.origin += tripoint_rel_ms::north;
        }
        const auto clip = fp3d_gpu_camera_math::clip_from_world( camera );
        REQUIRE( clip );
        const fp3d_camera::pose pose{ camera.yaw_degrees, camera.pitch_degrees,
                                      { camera.eye_east, camera.eye_height, camera.eye_south } };
        const auto frame = history.prepare( scene, pose, *clip, width, height, false, clock,
                                           compiled.revision, { 0, 240 } );
        REQUIRE( frame );
        if( !frame->previous ) {
            CHECK( frame->frame_counter == 0 );
        } else {
            CHECK( frame->frame_counter > 0 );
        }
        auto values = iris_scene_uniforms( *frame, camera.near_clip, camera.far_clip );
        values.merge( iris_shadow_uniforms( fp3d_gpu_camera_math::sun_shadow_clip_from_world(
                         { .65f, .35f, .67f }, {}, 96.f, graph.shadow_resolution() ), pose.eye ) );
        auto *command = SDL_AcquireGPUCommandBuffer( device );
        REQUIRE( command );
        if( sky_input ) {
            const auto &m = clip->elements;
            auto &sky = sky_only.sky.emplace();
            sky.right_daylight = { m[0], m[1], m[2], 1.f };
            sky.up_twilight = { m[4], m[5], m[6], 0.f };
            sky.forward_clouds = { m[12], m[13], m[14], .45f };
            sky.sun_moonlight = { scene.sky.sun_x, scene.sky.sun_y, scene.sky.sun_z, 0.f };
            sky.screen_flash_time = { 1.f / width, 1.f / height, 0.f, ( index + 1 ) / 30.f };
            sky.star_cloud_mode[1] = fp3d_gpu::sky_cloud_count;
        }
        world_pass_targets sky_targets;
        sky_targets.iris_sky = respect_pack ? &compiled.native_sky : nullptr;
        REQUIRE( record_world( command, *gpu.target, sky_only, atlas.get(), pipelines, meshes,
                               nullptr, nullptr, {}, sky_input ? &native_sky : nullptr, true,
                               nullptr, nullptr, nullptr, nullptr, true, sky_targets ) );
        const auto download = [&]( SDL_GPUTexture *texture, Uint32 offset ) {
            SDL_GPUTextureRegion src{};
            src.texture = texture;
            src.w = width;
            src.h = height;
            src.d = 1;
            const SDL_GPUTextureTransferInfo dst{ gpu.readback, offset, width, height };
            auto *copy = SDL_BeginGPUCopyPass( command );
            REQUIRE( copy );
            SDL_DownloadFromGPUTexture( copy, &src, &dst );
            SDL_EndGPUCopyPass( copy );
        };
        const Uint32 native_offset = frame_bytes * ( captured_stages + 1 );
        if( sky_input && index == warmup ) {
            download( gpu.target->native_color(), native_offset );
        }
        std::vector<std::string> saved_stages;
        std::array<bool, 2> captured_clouds{};
        const Uint32 clouds_offset = frame_bytes * ( captured_stages + 2 );
        const auto observe = [&]( const fp3d_iris::graph_pass &pass, const fp3d_iris::pack_graph_images &images ) {
            if( index != warmup + 4 && index != warmup + 5 ) {
                return true;
            }
            if( pass.program == "deferred1" || pass.program == "deferred2" ) {
                const bool temporal = pass.program == "deferred2";
                const std::string_view attachment = temporal ? "colortex11:" : "colortex9:";
                const auto output = std::find_if( pass.writes.begin(), pass.writes.end(),
                [&]( const std::string &write ) { return write.compare( 0, attachment.size(), attachment ) == 0; } );
                if( output != pass.writes.end() ) {
                    const auto &spec = images.specs.at( *output );
                    if( spec.format == SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT &&
                        spec.width == width && spec.height == height ) {
                        download( images.textures.images().at( *output ),
                                  clouds_offset + 2 * frame_bytes * temporal );
                        captured_clouds[temporal] = true;
                    }
                }
            }
            if( pass.program != "deferred4" && pass.program != "composite1" &&
                pass.program != "composite4" && pass.program != "composite19" ) {
                return true;
            }
            for( const auto &name : pass.writes ) {
                const auto &spec = images.specs.at( name );
                if( name.compare( 0, 10, "colortex0:" ) == 0 &&
                    spec.format == SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT &&
                    spec.width == width && spec.height == height ) {
                    REQUIRE( saved_stages.size() < captured_stages );
                    saved_stages.push_back( pass.program );
                    download( images.textures.images().at( name ), frame_bytes * saved_stages.size() );
                }
            }
            return true;
        };
        REQUIRE( graph.record( command, *gpu.target, slots[index % 2], ( index + 1 ) / 30.f,
                               std::move( values ), { atlas.get(), { gpu.target->color_format(), 1, 1 } },
                               empty, {}, {}, empty, empty, index ? &slots[( index - 1 ) % 2] : nullptr,
                               frame->previous.has_value() && ( !fresh_motion || index < warmup ), observe ) );
        history.presented( *frame );
        const bool save = index >= warmup;
        if( save ) {
            download( gpu.target->native_color(), 0 );
        }
        if( !history_output.empty() && index + 1 >= warmup ) {
            const auto &images = *slots[index % 2].images;
            SDL_GPUColorTargetInfo muted{};
            muted.texture = images.textures.images().at( history_output );
            muted.clear_color = history_clear;
            muted.load_op = SDL_GPU_LOADOP_CLEAR;
            muted.store_op = SDL_GPU_STOREOP_STORE;
            auto *pass = SDL_BeginGPURenderPass( command, &muted, 1, nullptr );
            REQUIRE( pass );
            SDL_EndGPURenderPass( pass );
        }
        auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence( command );
        REQUIRE( fence );
        const bool finished = SDL_WaitForGPUFences( device, true, &fence, 1 );
        SDL_ReleaseGPUFence( device, fence );
        REQUIRE( finished );
        if( save ) {
            void *pixels = SDL_MapGPUTransferBuffer( device, gpu.readback, false );
            REQUIRE( pixels );
            if( sky_input && index == warmup ) {
                const auto *native = static_cast<const Uint8 *>( pixels ) + native_offset;
                size_t coloured = 0;
                for( size_t i = 0; i < frame_bytes; i += 4 ) {
                    coloured += native[i] || native[i + 1] || native[i + 2];
                }
                WARN( "Iris native sky input: " << coloured << " coloured pixels" );
                if( respect_pack && !compiled.native_sky.background && !compiled.native_sky.clouds ) {
                    if( compiled.native_sky.sun ) {
                        CHECK( coloured > 0 );
                        CHECK( coloured < width * height / 20 );
                    } else {
                        CHECK( coloured == 0 );
                    }
                } else if( !respect_pack ) {
                    CHECK( coloured == width * height );
                }
            }
            const auto filename = std::filesystem::u8path( directory ) /
                                  ( "sky-" + std::to_string( index - warmup ) + ".bmp" );
            const auto utf8 = filename.u8string();
            const std::string output( utf8.begin(), utf8.end() );
            auto *surface = SDL_CreateSurfaceFrom( width, height, SDL_PIXELFORMAT_RGBA32, pixels, width * 4 );
            const bool written = surface && SDL_SaveBMP( surface, output.c_str() );
            SDL_DestroySurface( surface );
            for( size_t stage = 0; stage < saved_stages.size(); ++stage ) {
                const auto stage_file = filename.parent_path() /
                                        ( filename.stem().string() + "-" + saved_stages[stage] + ".r11g11b10" );
                std::ofstream output_stage( stage_file, std::ios::binary );
                output_stage.write( static_cast<const char *>( pixels ) + frame_bytes * ( stage + 1 ),
                                    frame_bytes );
                REQUIRE( output_stage );
            }
            for( size_t stage = 0; stage < captured_clouds.size(); ++stage ) {
                if( captured_clouds[stage] ) {
                    const char *suffix = stage ? "-cloud-history.rgba16f" : "-cloud-current.rgba16f";
                    std::ofstream output_stage( filename.parent_path() /
                                                ( filename.stem().string() + suffix ), std::ios::binary );
                    output_stage.write( static_cast<const char *>( pixels ) + clouds_offset +
                                        2 * frame_bytes * stage, 2 * frame_bytes );
                    REQUIRE( output_stage );
                }
            }
            SDL_UnmapGPUTransferBuffer( device, gpu.readback );
            REQUIRE( written );
        }
    }
}

static void check_photon_lpv_history( SDL_GPUDevice *device, const fp3d_iris::scene_post &graph,
                                      std::uint64_t revision )
{
    using namespace fp3d_gpu_world_qa;
    REQUIRE( graph.uses_shadow() );
    std::unique_ptr<SDL_Renderer, decltype( &SDL_DestroyRenderer )> renderer(
        SDL_CreateGPURenderer( device, nullptr ), SDL_DestroyRenderer );
    REQUIRE( renderer );
    fp3d_gpu::scene_target target;
    REQUIRE( target.initialize( renderer.get(), 256, 256, true ) );
    auto atlas = fp3d_iris::create_graph_texture( device, { target.color_format(), 1, 1 },
                 SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER );
    REQUIRE( atlas );
    prepared_world world;
    fp3d_geometry::quad_mesh_sink sink( world.geometry );
    const fp3d_materials::uv_rect uv{ 0, 0, 1, 1 };
    fp3d_geometry::floor_face( sink, .5f, .5f, 0.f, uv, .5f );
    world.instances.resize( 1 );
    world.batches = { { 0, 6, 0, 1, false, false, false, 10046, true } };
    world.opaque_batches = world.badge_end = world.blend_end = 1;
    fp3d_gpu::indexed_mesh mesh;
    fp3d_gpu::upload_buffer instances;
    REQUIRE( mesh.initialize( device, world.geometry, graph.uses_mesh_tangents() ) );
    REQUIRE( stage_instances( device, world.instances, instances, false ) );
    const world_meshes meshes{ mesh, nullptr, {}, instances.get() };

    constexpr Uint32 edge = 64;
    constexpr Uint32 voxels = edge * edge * edge;
    constexpr Uint32 light_bytes = voxels * 4 * sizeof( Uint16 );
    const SDL_GPUTransferBufferCreateInfo download{ SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD,
                                                   2 * light_bytes + voxels, 0 };
    const auto release_transfer = [device]( SDL_GPUTransferBuffer *data ) {
        SDL_ReleaseGPUTransferBuffer( device, data );
    };
    std::unique_ptr<SDL_GPUTransferBuffer, decltype( release_transfer )> readback(
        SDL_CreateGPUTransferBuffer( device, &download ), release_transfer );
    REQUIRE( readback );

    fp3d_snapshot::scene_snapshot scene;
    scene.sky.sun_y = scene.sky.daylight = 1.f;
    fp3d_gpu_camera_math::camera camera;
    camera.pitch_degrees = 60.f;
    camera.eye_height = 2.f;
    camera.eye_south = 1.5f;
    camera.near_clip = fp3d_camera::near_clip;
    camera.far_clip = fp3d_camera::far_clip;
    const auto clip = fp3d_gpu_camera_math::clip_from_world( camera );
    REQUIRE( clip );
    const fp3d_camera::pose pose{ camera.yaw_degrees, camera.pitch_degrees,
                                { camera.eye_east, camera.eye_height, camera.eye_south } };
    fp3d_iris::frame_history history;
    std::array<fp3d_iris::scene_post::frame_slot, 3> slots;
    std::array<size_t, 2> previous_light{};
    std::array<std::vector<Uint8>, 2> previous_volumes;
    for( size_t index = 0; index < slots.size(); ++index ) {
        CAPTURE( index );
        const auto frame = history.prepare( scene, pose, *clip, 256, 256, false,
                                           fp3d_iris::read_world_clock( calendar::turn_zero + 12_hours ),
                                           revision, {} );
        REQUIRE( frame );
        auto values = iris_scene_uniforms( *frame, fp3d_camera::near_clip, fp3d_camera::far_clip );
        values["frameCounter"] = std::vector<std::int32_t>{ static_cast<std::int32_t>( index ) };
        values.merge( iris_shadow_uniforms( fp3d_gpu_camera_math::sun_shadow_clip_from_world(
                         { 0.f, 1.f, 0.f }, {}, 96.f, graph.shadow_resolution() ), pose.eye ) );
        auto *command = SDL_AcquireGPUCommandBuffer( device );
        REQUIRE( command );
        if( index == 0 ) {
            auto *upload = SDL_BeginGPUCopyPass( command );
            REQUIRE( upload );
            REQUIRE( mesh.record( upload ) );
            REQUIRE( instances.record( upload ) );
            SDL_EndGPUCopyPass( upload );
        }
        SDL_GPUColorTargetInfo color{};
        color.clear_color = { .1f, .2f, .3f, 1.f };
        color.load_op = SDL_GPU_LOADOP_CLEAR;
        color.store_op = SDL_GPU_STOREOP_STORE;
        color.texture = atlas.get();
        auto *clear = SDL_BeginGPURenderPass( command, &color, 1, nullptr );
        REQUIRE( clear );
        SDL_EndGPURenderPass( clear );
        color.texture = target.native_color();
        SDL_GPUDepthStencilTargetInfo depth{};
        depth.texture = target.depth();
        depth.clear_depth = 1.f;
        depth.load_op = SDL_GPU_LOADOP_CLEAR;
        depth.store_op = SDL_GPU_STOREOP_STORE;
        depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
        depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
        clear = SDL_BeginGPURenderPass( command, &color, 1, &depth );
        REQUIRE( clear );
        SDL_EndGPURenderPass( clear );
        const auto empty = []( auto &&... ) { return true; };
        const auto shadows = [&]( std::string_view name, const fp3d_iris::shader_layout &layout,
                                   const fp3d_iris::uniform_values &uniforms, fp3d_iris::graphics_stage &stage ) {
            if( index != 0 ) {
                return true;
            }
            const auto bound = bind_iris_shadow_draws( world, meshes, layout, uniforms, stage, graph, name, -1 );
            INFO( bound.error );
            INFO( ( bound.missing.empty() ? "" : bound.missing.front() ) );
            REQUIRE( bound.error.empty() );
            REQUIRE( bound.missing.empty() );
            return true;
        };
        auto &slot = slots[index];
        const auto *prior = index ? &slots[index - 1] : nullptr;
        const bool recorded = graph.record( command, target, slot, static_cast<float>( index ), std::move( values ),
                                            { atlas.get(), { target.color_format(), 1, 1 } },
                                            empty, {}, {}, empty, shadows, prior, false );
        if( !recorded ) {
            const std::string error = SDL_GetError();
            SDL_CancelGPUCommandBuffer( command );
            FAIL( "Photon LPV recording: " << error );
        }

        auto *copy = SDL_BeginGPUCopyPass( command );
        REQUIRE( copy );
        const auto &images = *slot.images;
        const auto light_copy = [&]( const std::string &name, Uint32 offset, SDL_GPUTextureFormat format ) {
            const auto &spec = images.specs.at( name );
            CHECK( spec.width == edge );
            CHECK( spec.height == edge );
            CHECK( spec.depth == edge );
            CHECK( spec.format == format );
            SDL_GPUTextureRegion source{};
            source.texture = images.textures.images().at( name );
            source.w = source.h = source.d = edge;
            const SDL_GPUTextureTransferInfo destination{ readback.get(), offset, edge, edge };
            SDL_DownloadFromGPUTexture( copy, &source, &destination );
        };
        light_copy( "customImage/light_img_a:1", 0, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT );
        light_copy( "customImage/light_img_b:1", light_bytes, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT );
        auto voxel = images.specs.lower_bound( "customImage/voxel_img:" );
        std::string voxel_name;
        while( voxel != images.specs.end() && voxel->first.compare( 0, 22, "customImage/voxel_img:" ) == 0 ) {
            voxel_name = voxel->first;
            ++voxel;
        }
        REQUIRE_FALSE( voxel_name.empty() );
        light_copy( voxel_name, 2 * light_bytes, SDL_GPU_TEXTUREFORMAT_R8_UINT );
        SDL_EndGPUCopyPass( copy );
        auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence( command );
        REQUIRE( fence );
        const bool finished = SDL_WaitForGPUFences( device, true, &fence, 1 );
        SDL_ReleaseGPUFence( device, fence );
        REQUIRE( finished );
        history.presented( *frame );
        const auto *pixel = static_cast<const Uint8 *>( SDL_MapGPUTransferBuffer( device, readback.get(), false ) );
        REQUIRE( pixel );
        const auto emitters = std::count_if( pixel + 2 * light_bytes, pixel + 2 * light_bytes + voxels,
        []( Uint8 id ) { return ( id & 127u ) == 46u; } );
        std::array<size_t, 2> lit{};
        for( size_t bank = 0; bank < lit.size(); ++bank ) {
            const auto *start = pixel + bank * light_bytes;
            if( index && bank != index % 2 ) {
                CHECK( std::equal( previous_volumes[bank].begin(), previous_volumes[bank].end(), start ) );
            }
            previous_volumes[bank].assign( start, start + light_bytes );
            for( size_t offset = bank * light_bytes; offset < ( bank + 1 ) * light_bytes; offset += 8 ) {
                std::array<Uint16, 4> rgba;
                std::memcpy( rgba.data(), pixel + offset, sizeof( rgba ) );
                lit[bank] += std::any_of( rgba.begin(), rgba.begin() + 3, []( Uint16 channel ) {
                    return channel > 0 && channel < 0x7c00;
                } );
            }
        }
        SDL_UnmapGPUTransferBuffer( device, readback.get() );
        WARN( "Photon LPV frame " << index << ": emitters=" << emitters << " lit A=" << lit[0] << " lit B=" << lit[1] );
        if( index == 0 ) {
            CHECK( emitters > 0 );
            CHECK( lit[0] > 0 );
            CHECK( lit[1] == 0 );
        } else {
            const size_t written = index % 2;
            CHECK( emitters == 0 );
            CHECK( lit[1 - written] == previous_light[1 - written] );
            CHECK( lit[written] > previous_light[1 - written] );
        }
        previous_light = lit;
    }
}

static void check_iris_pack_options( SDL_GPUDevice *device, fp3d_iris::scene_post &graph )
{
    using namespace fp3d_shaderpacks;
    const auto original = selected_iris_pack();
    REQUIRE( original.source );
    const auto &pack = *original.source;
    CHECK_FALSE( pack.settings.options.count( "CONFIG_INCLUDED" ) );
    CHECK( pack.settings.options.at( "TINT" ).toggle );
    CHECK( pack.settings.options.at( "RED" ).values == std::vector<std::string>{ "51", "153", "204" } );
    CHECK( pack.settings.options.at( "BOOST" ).default_value == "64.0" );
    CHECK( pack.settings.profiles.at( "high" ).values.at( "TINT" ) == "true" );
    CHECK_FALSE( pack.settings.profiles.count( "cycle" ) );
    CHECK( pack.properties.screen_columns.at( "" ) == 3 );
    CHECK( pack.properties.screen_columns.at( "lighting" ) == 1 );
    CHECK( fp3d_iris::shader_setting_label( pack.properties, "zh_CN", "screen.lighting", "" ) == "光照" );
    CHECK( fp3d_iris::shader_setting_label( pack.properties, "zh_CN", "value.RED.204", "" ) == "High red" );
    CHECK_FALSE( apply_iris_configuration( { {}, { { "RED", "512" } } } ) );
    CHECK( selected_iris_pack().revision == original.revision );

    std::unique_ptr<SDL_Renderer, decltype( &SDL_DestroyRenderer )> renderer(
        SDL_CreateGPURenderer( device, nullptr ), SDL_DestroyRenderer );
    REQUIRE( renderer );
    fp3d_gpu::scene_target target;
    REQUIRE( target.initialize( renderer.get(), 16, 16 ) );
    const SDL_GPUTransferBufferCreateInfo download{ SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, 4, 0 };
    const auto release_transfer = [device]( SDL_GPUTransferBuffer *transfer ) {
        SDL_ReleaseGPUTransferBuffer( device, transfer );
    };
    std::unique_ptr<SDL_GPUTransferBuffer, decltype( release_transfer )> readback(
        SDL_CreateGPUTransferBuffer( device, &download ), release_transfer );
    REQUIRE( readback );

    const auto check_pixel = [&]( const std::array<Uint8, 4> &expected, bool tuned ) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 15 );
        while( poll_iris_compilation().running && std::chrono::steady_clock::now() < deadline ) {
            SDL_Delay( 10 );
        }
        const auto &compiled = poll_iris_compilation();
        REQUIRE_FALSE( compiled.running );
        INFO( ( compiled.diagnostics.empty() ? "" : compiled.diagnostics.front() ) );
        REQUIRE( compiled.diagnostics.empty() );
        const auto has_program = [&]( const char *name ) {
            return std::any_of( compiled.stages.begin(), compiled.stages.end(), [&]( const auto &stage ) {
                return stage.program == name;
            } );
        };
        CHECK( has_program( "prepare" ) == tuned );
        CHECK( has_program( "composite" ) != tuned );
        INFO( SDL_GetError() );
        REQUIRE( graph.update( device, compiled ) );
        fp3d_iris::scene_post::frame_slot slot;
        auto *command = SDL_AcquireGPUCommandBuffer( device );
        REQUIRE( command );
        REQUIRE( graph.record( command, target, slot, 1.f, {}, {}, {}, {}, {}, {}, {}, nullptr, false ) );
        auto *copy = SDL_BeginGPUCopyPass( command );
        REQUIRE( copy );
        SDL_GPUTextureRegion source{};
        source.texture = target.native_color();
        source.w = source.h = source.d = 1;
        const SDL_GPUTextureTransferInfo destination{ readback.get(), 0, 1, 1 };
        SDL_DownloadFromGPUTexture( copy, &source, &destination );
        SDL_EndGPUCopyPass( copy );
        auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence( command );
        REQUIRE( fence );
        const bool finished = SDL_WaitForGPUFences( device, true, &fence, 1 );
        SDL_ReleaseGPUFence( device, fence );
        REQUIRE( finished );
        const auto *bytes = SDL_MapGPUTransferBuffer( device, readback.get(), false );
        REQUIRE( bytes );
        std::array<Uint8, 4> actual;
        std::memcpy( actual.data(), bytes, actual.size() );
        SDL_UnmapGPUTransferBuffer( device, readback.get() );
        CHECK( actual == expected );
        const auto final = std::find_if( compiled.stages.begin(), compiled.stages.end(),
        []( const auto &stage ) {
            return stage.program == "final" && stage.stage == "frag";
        } );
        REQUIRE( final != compiled.stages.end() );
        return final->cache_key;
    };

    const auto default_key = check_pixel( { 51, 0, 64, 255 }, false );
    const fp3d_iris::shader_configuration tuned{ "high", { { "BOOST", "128.0" } } };
    REQUIRE( apply_iris_configuration( tuned ) );
    CHECK_FALSE( selected_iris_pack().revision == original.revision );
    const auto tuned_key = check_pixel( { 204, 130, 128, 255 }, true );
    CHECK( tuned_key != default_key );
    REQUIRE( choose( "options-other" ) );
    CHECK( selected_iris_pack().source->configuration == fp3d_iris::shader_configuration{} );
    CHECK( selected_iris_pack().source->configuration_warning.empty() );
    check_pixel( { 51, 0, 64, 255 }, false );
    REQUIRE( choose( "options-test" ) );
    CHECK( selected_iris_pack().source->configuration == tuned );
    CHECK( check_pixel( { 204, 130, 128, 255 }, true ) == tuned_key );
    request_reload();
    CHECK( selected_iris_pack().source->configuration == tuned );
    CHECK( check_pixel( { 204, 130, 128, 255 }, true ) == tuned_key );
    REQUIRE( apply_iris_configuration( {} ) );
    CHECK( check_pixel( { 51, 0, 64, 255 }, false ) == default_key );
    const auto configuration_file = std::filesystem::u8path( PATH_INFO::user_dir() ) /
                                    "iris-options" / "options-test.json";
    {
        std::ofstream malformed( configuration_file, std::ios::binary | std::ios::trunc );
        REQUIRE( malformed );
        malformed << "[";
    }
    request_reload();
    CHECK_FALSE( selected_iris_pack().source->configuration_warning.empty() );
    CHECK( check_pixel( { 51, 0, 64, 255 }, false ) == default_key );
    REQUIRE( apply_iris_configuration( {} ) );
    CHECK( selected_iris_pack().source->configuration_warning.empty() );
    REQUIRE( choose( "off" ) );
    CHECK( poll_iris_compilation().stages.empty() );
}

static void check_iris_scaled_viewport( SDL_GPUDevice *device,
                                        const fp3d_iris::scene_post &graph )
{
    constexpr Uint32 width = 32;
    constexpr Uint32 height = 16;
    std::unique_ptr<SDL_Renderer, decltype( &SDL_DestroyRenderer )> renderer(
        SDL_CreateGPURenderer( device, nullptr ), SDL_DestroyRenderer );
    REQUIRE( renderer );
    fp3d_gpu_world_qa::resources gpu( device );
    REQUIRE( gpu.target->initialize( renderer.get(), width, height ) );
    const SDL_GPUTransferBufferCreateInfo download{ SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD,
                                                   4 * width * height, 0 };
    gpu.readback = SDL_CreateGPUTransferBuffer( device, &download );
    REQUIRE( gpu.readback );
    auto *command = SDL_AcquireGPUCommandBuffer( device );
    REQUIRE( command );
    fp3d_iris::scene_post::frame_slot slot;
    REQUIRE( graph.record( command, *gpu.target, slot, 1.f ) );
    auto *copy = SDL_BeginGPUCopyPass( command );
    REQUIRE( copy );
    SDL_GPUTextureRegion region{};
    region.texture = gpu.target->native_color();
    region.w = width;
    region.h = height;
    region.d = 1;
    const SDL_GPUTextureTransferInfo destination{ gpu.readback, 0, width, height };
    SDL_DownloadFromGPUTexture( copy, &region, &destination );
    SDL_EndGPUCopyPass( copy );
    gpu.fence = SDL_SubmitGPUCommandBufferAndAcquireFence( command );
    REQUIRE( gpu.fence );
    REQUIRE( SDL_WaitForGPUFences( device, true, &gpu.fence, 1 ) );
    const auto *pixels = static_cast<const Uint8 *>( SDL_MapGPUTransferBuffer( device, gpu.readback,
                         false ) );
    REQUIRE( pixels );
    for( Uint32 y = 0; y < height; ++y ) {
        for( Uint32 x = 0; x < width; ++x ) {
            CAPTURE( x, y );
            const auto *pixel = pixels + 4 * ( y * width + x );
            if( x == 0 && y == 0 ) {
                CHECK( pixel[0] == 4 );
                CHECK( pixel[1] == 1 );
                CHECK( pixel[2] == 20 );
                continue;
            }
            const bool written = x >= 8 && x < 16 && y >= 2 && y < 6;
            CHECK( pixel[0] == ( written ? x : 0 ) );
            CHECK( pixel[1] == ( written ? y : 0 ) );
            CHECK( pixel[2] == ( written ? 40 + y - 2 : 0 ) );
        }
    }
    SDL_UnmapGPUTransferBuffer( device, gpu.readback );
}

TEST_CASE( "fp3d_iris_matrix_accessors_keep_the_world_light_fixed", "[fp3d][iris]" )
{
    using namespace fp3d_iris;
    pack_text pack;
    pack.files["shaders.properties"] =
        "uniform.vec3.worldLight = vec3("
        "gbufferModelViewInverse.0.0 * sunPosition.x + gbufferModelViewInverse.1.0 * sunPosition.y + gbufferModelViewInverse.2.0 * sunPosition.z,"
        "gbufferModelViewInverse.0.1 * sunPosition.x + gbufferModelViewInverse.1.1 * sunPosition.y + gbufferModelViewInverse.2.1 * sunPosition.z,"
        "gbufferModelViewInverse.0.2 * sunPosition.x + gbufferModelViewInverse.1.2 * sunPosition.y + gbufferModelViewInverse.2.2 * sunPosition.z)\n";
    const auto properties = inspect_properties( pack );
    const std::array<float, 3> light{ .657651f, .728333f, .192423f };
    for( const auto &angle : { std::array{ 31.f, -22.f }, std::array{ 41.f, -16.f },
                              std::array{ 48.f, -28.f }, std::array{ 149.f, 27.f } } ) {
        CAPTURE( angle[0], angle[1] );
        fp3d_gpu_camera_math::camera camera;
        camera.yaw_degrees = angle[0];
        camera.pitch_degrees = angle[1];
        camera.aspect = 3840.f / 2040.f;
        const auto clip = fp3d_gpu_camera_math::clip_from_world( camera );
        REQUIRE( clip );
        frame_inputs frame{};
        frame.current.clip_from_scene = *clip;
        frame.sun_direction = light;
        auto values = fp3d_gpu_world_qa::iris_scene_uniforms( frame, camera.near_clip, camera.far_clip );
        const auto error = apply_custom_uniforms( properties, { "worldLight" }, values );
        INFO( error );
        REQUIRE( error.empty() );
        const auto &evaluated = std::get<std::vector<float>>( values.at( "worldLight" ) );
        for( size_t axis = 0; axis < light.size(); ++axis ) {
            CHECK( evaluated[axis] == Approx( light[axis] * 100.f ).margin( .001f ) );
        }
    }
}

TEST_CASE( "fp3d_iris_preserves_authored_cloud_and_aa_defaults", "[fp3d][iris]" )
{
    using namespace fp3d_iris;
    const auto source = R"(
#define CLOUDS_TEMPORAL_UPSCALING 4 // [1 2 3 4]
#define CLOUDS_ACCUMULATION_LIMIT 20
#define TAA
#define FXAA
#ifdef TAA
#endif
#ifdef FXAA
#endif
)";
    const auto make_pack = [&]( const std::string &code ) {
        pack_source pack;
        pack.text.files.emplace( "settings.glsl", code );
        pack.settings = inspect_shader_settings( pack.text, pack.properties );
        return pack;
    };

    auto defaults = make_pack( source );
    configure_pack_source( defaults, {} );
    CHECK( defaults.effective_options.values.empty() );
    CHECK( defaults.text.files.at( "settings.glsl" ) == source );
    CHECK( defaults.settings.options.count( "CLOUDS_ACCUMULATION_LIMIT" ) == 0 );

    auto override = make_pack( source );
    configure_pack_source( override, { {}, { { "TAA", "false" }, { "CLOUDS_TEMPORAL_UPSCALING", "1" } } } );
    const auto &modified = override.text.files.at( "settings.glsl" );
    CHECK( modified.find( "//#define TAA\n" ) != std::string::npos );
    CHECK( modified.find( "#define CLOUDS_TEMPORAL_UPSCALING 1 " ) != std::string::npos );
    CHECK( modified.find( "#define CLOUDS_ACCUMULATION_LIMIT 20\n" ) != std::string::npos );
}

TEST_CASE( "fp3d_iris_reports_real_pack_compile_coverage", "[.][iris_pack_coverage]" )
{
    using namespace fp3d_shaderpacks;
    const char *pick = std::getenv( "CATA_IRIS_TEST_PACK_NAME" );
    const char *folder = std::getenv( "CATA_IRIS_TEST_PACK_ROOT" );
    REQUIRE( pick );
    REQUIRE( folder );
    REQUIRE( std::filesystem::u8path( directory() ) == std::filesystem::u8path( folder ) );
    struct video_scope {
        bool active = false;
        ~video_scope() {
            if( active ) {
                SDL_QuitSubSystem( SDL_INIT_VIDEO );
            }
        }
    } graph_video;
    std::unique_ptr<SDL_GPUDevice, decltype( &SDL_DestroyGPUDevice )> device(
        nullptr, SDL_DestroyGPUDevice );
    if( std::getenv( "CATA_IRIS_TEST_GRAPH" ) ) {
        REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
        graph_video.active = true;
        device.reset( SDL_CreateGPUDevice( SDL_GPU_SHADERFORMAT_DXIL, true, "direct3d12" ) );
        REQUIRE( device );
    }
    struct compiler_scope {
        ~compiler_scope() {
            stop_iris_compilation();
            set_iris_gpu_device( nullptr );
        }
    } compiler;
    set_iris_gpu_device( device.get() );
    REQUIRE( choose( pick ) );
    if( std::getenv( "CATA_IRIS_TEST_PHOTON_OPTIONS" ) ) {
        const auto selected = selected_iris_pack();
        REQUIRE( selected.source );
        CHECK( selected.source->settings.options.at( "COLORED_LIGHTS" ).default_value == "false" );
        CHECK( selected.source->settings.profiles.count( "ultra" ) == 1 );
        REQUIRE( apply_iris_configuration( { {}, { { "COLORED_LIGHTS", "true" }, { "VOXEL_VOLUME_SIZE", "64" } } } ) );
    }
    const bool test_pbr = std::getenv( "CATA_IRIS_TEST_PHOTON_PBR" ) != nullptr;
    if( test_pbr ) {
        REQUIRE( apply_iris_configuration( { {}, { { "NORMAL_MAPPING", "true" },
                    { "SPECULAR_MAPPING", "true" } } } ) );
    }
    REQUIRE( poll_iris_compilation().running );
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes( 4 );
    while( poll_iris_compilation().running && std::chrono::steady_clock::now() < deadline ) {
        SDL_Delay( 20 );
    }
    const auto &compiled = poll_iris_compilation();
    REQUIRE_FALSE( compiled.running );
    if( std::getenv( "CATA_IRIS_TEST_PLANT_WIND" ) ) {
        const auto uses_wind = []( const auto &stage ) {
            return stage.stage == "vert" && stage.layout.uniforms.count( "cata_iris_plant_wind" ) &&
                   stage.layout.uniforms.count( "cata_iris_plant_exposure" );
        };
        CHECK( std::any_of( compiled.stages.begin(), compiled.stages.end(), [&]( const auto &stage ) {
            return is_iris_terrain_program( stage.program ) && uses_wind( stage );
        } ) );
        CHECK( std::any_of( compiled.stages.begin(), compiled.stages.end(), [&]( const auto &stage ) {
            return is_iris_shadow_program( stage.program ) && uses_wind( stage );
        } ) );
    }
    const auto diagnostic_count = compiled.diagnostics.size();
    WARN( "Iris pack coverage: " << pick << " compiled=" << compiled.stages.size() <<
          " diagnostics=" << diagnostic_count );
    for( const auto &stage : compiled.stages ) {
        WARN( "Iris compiled: " << stage.program << " " << stage.stage );
    }
    for( const auto &[name, texture] : compiled.textures ) {
        WARN( "Iris prepared texture: " << name << " " << texture.width << "x" << texture.height <<
              "x" << texture.depth << " " << texture.bytes.size() << " bytes" );
    }
    for( const auto &diagnostic : compiled.diagnostics ) {
        WARN( "Iris diagnostic: " << diagnostic );
    }
    for( const auto &diagnostic : compiled.water_diagnostics ) {
        WARN( "Iris water diagnostic: " << diagnostic );
    }
    for( const auto &program : compiled.unused_minecraft_programs ) {
        WARN( "Iris inactive Minecraft-only draw: " << program );
    }
    for( const auto &program : compiled.inactive_graphics_programs ) {
        WARN( "Iris shader pair unconditionally discards: " << program );
    }
    for( const auto &[program, reason] : compiled.graphics_fallbacks ) {
        WARN( "Iris graphics fallback: " << program << " " << reason );
    }
    if( std::getenv( "CATA_IRIS_TEST_FULL_PACK" ) ) {
        REQUIRE( compiled.diagnostics.empty() );
        REQUIRE( compiled.water_diagnostics.empty() );
        if( std::string_view( pick ) == "photon_v1.4.zip" ) {
            // Check the exact intentional fallbacks, so substitutions also fail.
            const std::vector<std::string> expected = {
                "gbuffers_damagedblock", "gbuffers_lightning", "gbuffers_line", "gbuffers_skytextured",
                "gbuffers_spidereyes", "gbuffers_textured", "gbuffers_voxels", "shadow_voxels"
            };
            std::vector<std::string> actual;
            for( const auto &fallback : compiled.graphics_fallbacks ) {
                actual.push_back( fallback.first );
            }
            std::sort( actual.begin(), actual.end() );
            CHECK( actual == expected );
        } else {
            CHECK( compiled.graphics_fallbacks.size() == 10 );
        }
        CHECK( status().find( "部分兼容" ) != std::string::npos );
    }
    if( device ) {
        for( const auto &diagnostic : compiled.diagnostics ) {
            REQUIRE( diagnostic.compare( 0, 26, "Unsupported Iris program: " ) == 0 );
        }
        const bool whole_pack = compiled.diagnostics.empty();
        auto subset = compiled;
        if( !whole_pack ) {
            subset.diagnostics.clear();
        }
        fp3d_iris::scene_post graph;
        SDL_ClearError();
        const bool ready = graph.update( device.get(), whole_pack ? compiled : subset );
        WARN( "Iris " << ( whole_pack ? "whole-pack" : "compiled-stage subset" ) << " GPU graph: "
              << ( ready ? "ready" : SDL_GetError() ) );
        if( std::getenv( "CATA_IRIS_TEST_SCALED_VIEWPORT" ) ) {
            REQUIRE( ready );
            REQUIRE( whole_pack );
            check_iris_scaled_viewport( device.get(), graph );
            return;
        }
        if( const char *sky_motion = std::getenv( "CATA_IRIS_TEST_SKY_MOTION" ) ) {
            REQUIRE( ready );
            REQUIRE( whole_pack );
            capture_iris_sky_motion( device.get(), graph, compiled, sky_motion );
            return;
        }
        if( test_pbr || std::getenv( "CATA_IRIS_TEST_TERRAIN_TINT" ) ) {
            REQUIRE( ready );
            REQUIRE( whole_pack );
            check_photon_terrain_tint( device.get(), graph, compiled.revision, test_pbr );
            return;
        }
        if( std::getenv( "CATA_IRIS_TEST_PACK_OPTIONS" ) ) {
            INFO( SDL_GetError() );
            REQUIRE( ready );
            REQUIRE( whole_pack );
            check_iris_pack_options( device.get(), graph );
            return;
        }
        if( std::getenv( "CATA_IRIS_TEST_PHOTON_LPV" ) ) {
            INFO( SDL_GetError() );
            REQUIRE( ready );
            REQUIRE( whole_pack );
            REQUIRE( compiled.water_diagnostics.empty() );
            check_photon_lpv_history( device.get(), graph, compiled.revision );
            return;
        }
        if( std::getenv( "CATA_IRIS_TEST_MISSING_FALLBACK_INPUT" ) ) {
            REQUIRE( whole_pack );
            CHECK( compiled.graphics_fallbacks.count( "gbuffers_hand" ) == 1 );
            CHECK_FALSE( ready );
            CHECK( std::string_view( SDL_GetError() ).find( "samples unavailable pack image: colortex31" ) !=
                   std::string_view::npos );
        }
        if( std::getenv( "CATA_IRIS_TEST_SETUP" ) ) {
            INFO( SDL_GetError() );
            REQUIRE( ready );
            REQUIRE( whole_pack );
            REQUIRE( compiled.stages.size() == 5 );
            CHECK( compiled.properties.required_features == std::vector<std::string>{ "COMPUTE_SHADERS" } );
            CHECK( compiled.unavailable_optional_features == std::vector<std::string>{
                "ENTITY_TRANSLUCENT", "UNKNOWN_TEST_FEATURE"
            } );
            CHECK( status().find( "未启用可选功能 ENTITY_TRANSLUCENT" ) != std::string::npos );
            std::unique_ptr<SDL_Renderer, decltype( &SDL_DestroyRenderer )> renderer(
                SDL_CreateGPURenderer( device.get(), nullptr ), SDL_DestroyRenderer );
            REQUIRE( renderer );
            const auto release_transfer = [&]( SDL_GPUTransferBuffer *transfer ) {
                SDL_ReleaseGPUTransferBuffer( device.get(), transfer );
            };
            const SDL_GPUTransferBufferCreateInfo download{ SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, 4, 0 };
            std::unique_ptr<SDL_GPUTransferBuffer, decltype( release_transfer )> readback(
                SDL_CreateGPUTransferBuffer( device.get(), &download ), release_transfer );
            REQUIRE( readback );
            std::array<fp3d_iris::scene_post::frame_slot, 2> slots;
            fp3d_gpu::scene_target target;
            const std::array<std::array<Uint8, 4>, 5> expected{ {
                    { 65, 1, 1, 255 }, { 65, 1, 2, 255 }, { 33, 2, 3, 255 },
                    { 33, 2, 4, 255 }, { 33, 1, 1, 255 }
                } };
            for( size_t frame = 0; frame < expected.size(); ++frame ) {
                CAPTURE( frame );
                const int width = frame < 2 ? 64 : 32;
                if( frame == 0 || frame == 2 ) {
                    target.reset();
                    REQUIRE( target.initialize( renderer.get(), width, 16 ) );
                }
                if( frame == 4 ) {
                    request_reload();
                    const auto reload_deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 10 );
                    while( poll_iris_compilation().running && std::chrono::steady_clock::now() < reload_deadline ) {
                        SDL_Delay( 10 );
                    }
                    REQUIRE_FALSE( compiled.running );
                    REQUIRE( compiled.diagnostics.empty() );
                    REQUIRE( graph.update( device.get(), compiled ) );
                }
                fp3d_iris::uniform_values values;
                if( frame == 0 || frame == 2 || frame == 4 ) {
                    values.emplace( "viewWidth", std::vector<float>{ static_cast<float>( width ) } );
                }
                auto *command = SDL_AcquireGPUCommandBuffer( device.get() );
                REQUIRE( command );
                auto &slot = slots[frame % 2];
                const auto *previous = frame ? &slots[( frame - 1 ) % 2] : nullptr;
                REQUIRE( graph.record( command, target, slot, static_cast<float>( frame ), std::move( values ),
                                       {}, {}, {}, {}, {}, {}, previous, false ) );
                auto *copy = SDL_BeginGPUCopyPass( command );
                REQUIRE( copy );
                SDL_GPUTextureRegion source{};
                source.texture = target.native_color();
                source.w = source.h = source.d = 1;
                const SDL_GPUTextureTransferInfo destination{ readback.get(), 0, 1, 1 };
                SDL_DownloadFromGPUTexture( copy, &source, &destination );
                SDL_EndGPUCopyPass( copy );
                auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence( command );
                REQUIRE( fence );
                const bool finished = SDL_WaitForGPUFences( device.get(), true, &fence, 1 );
                SDL_ReleaseGPUFence( device.get(), fence );
                REQUIRE( finished );
                const auto *bytes = SDL_MapGPUTransferBuffer( device.get(), readback.get(), false );
                REQUIRE( bytes );
                std::array<Uint8, 4> actual;
                std::memcpy( actual.data(), bytes, actual.size() );
                SDL_UnmapGPUTransferBuffer( device.get(), readback.get() );
                CHECK( actual == expected[frame] );
            }
            for( const char *id : { "required-feature-test", "conditional-feature-test" } ) {
                CAPTURE( id );
                REQUIRE( choose( id ) );
                const auto rejection_deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 10 );
                while( poll_iris_compilation().running && std::chrono::steady_clock::now() < rejection_deadline ) {
                    SDL_Delay( 10 );
                }
                const auto &rejected = poll_iris_compilation();
                REQUIRE_FALSE( rejected.running );
                CHECK( rejected.missing_required_features );
                CHECK( rejected.stages.empty() );
                CHECK( rejected.diagnostics == std::vector<std::string>{
                    "Unsupported required Iris feature: ENTITY_TRANSLUCENT",
                    "Unsupported required Iris feature: UNKNOWN_TEST_FEATURE"
                } );
                CHECK_FALSE( graph.update( device.get(), rejected ) );
                CHECK( std::string_view( SDL_GetError() ).find( "Unsupported required Iris feature" ) !=
                       std::string_view::npos );
                CHECK( status().find( "当前使用原生 3D 画面" ) != std::string::npos );
            }
            REQUIRE( choose( "off" ) );
            return;
        }
        if( std::getenv( "CATA_IRIS_TEST_FRAME" ) ) {
            INFO( SDL_GetError() );
            REQUIRE( ready );
            using namespace fp3d_gpu_world_qa;
            const Uint32 extent = std::getenv( "CATA_IRIS_TEST_LARGE_FRAME" ) ? 256 : 64;
            const Uint32 image_bytes = extent * extent * 4;
            const bool test_water_background = std::getenv( "CATA_IRIS_TEST_WATER_BACKGROUND" ) != nullptr;
            const bool test_glass = std::getenv( "CATA_IRIS_TEST_GLASS" ) != nullptr;
            const bool test_water = test_glass || test_water_background || std::getenv( "CATA_IRIS_TEST_WATER" ) != nullptr;
            const bool test_weather = std::getenv( "CATA_IRIS_TEST_WEATHER" ) != nullptr;
            const bool test_immersion = std::getenv( "CATA_IRIS_TEST_IMMERSION_HISTORY" ) != nullptr;
            const bool test_water_depth = test_water &&
                                          std::getenv( "CATA_IRIS_TEST_WATER_DEPTH" ) != nullptr;
            const bool trace_water = test_water && !test_water_background &&
                                     std::getenv( "CATA_IRIS_TEST_FINITE_WATER" );
            const std::array<std::string_view, 6> trace_stages{
                "deferred", "gbuffers_water", "composite", "composite1", "composite2", "final"
            };
            std::array<std::vector<Uint8>, trace_stages.size()> trace_baseline;
            const bool test_custom_images = std::getenv( "CATA_IRIS_TEST_CUSTOM_IMAGES" ) != nullptr;
            const bool test_storage_buffers = std::getenv( "CATA_IRIS_TEST_STORAGE_BUFFERS" ) != nullptr;
            const auto make_color = [&]( Uint32 size ) {
                return fp3d_iris::create_graph_texture( device.get(),
                       { fp3d_gpu::scene_target::color_format(), size, size },
                       SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER );
            };
            std::unique_ptr<SDL_Renderer, decltype( &SDL_DestroyRenderer )> renderer(
                SDL_CreateGPURenderer( device.get(), nullptr ), SDL_DestroyRenderer );
            REQUIRE( renderer );
            fp3d_gpu::scene_target target;
            REQUIRE( target.initialize( renderer.get(), extent, extent, true ) );
            auto atlas = make_color( 1 );
            REQUIRE( atlas );
            const Uint32 refraction_offset = 4 * image_bytes;
            const Uint32 translucency_offset = 5 * image_bytes;
            const Uint32 frame_bytes = test_water_depth ? 7 * image_bytes :
                                       test_weather ? 4 * image_bytes : test_water ? 2 * image_bytes : image_bytes;
            const Uint32 trace_stride = image_bytes * 4;
            const Uint32 exposure_offset = frame_bytes + ( trace_water ?
                                           static_cast<Uint32>( trace_stages.size() ) * trace_stride : 0 );
            const SDL_GPUTransferBufferCreateInfo download{ SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD,
                      exposure_offset + ( test_immersion ? static_cast<Uint32>( sizeof( Uint16 ) ) : 0 ), 0 };
            std::unique_ptr<SDL_GPUTransferBuffer, std::function<void( SDL_GPUTransferBuffer * )>> readback(
                SDL_CreateGPUTransferBuffer( device.get(), &download ), [&]( SDL_GPUTransferBuffer *buffer ) {
                    SDL_ReleaseGPUTransferBuffer( device.get(), buffer );
                } );
            REQUIRE( readback );
            fp3d_snapshot::scene_snapshot scene;
            scene.sky.sun_y = 1.f;
            scene.sky.daylight = 1.f;
            const auto brightness = fp3d_iris::eye_brightness_at( scene.origin,
                                    { { scene.origin, 8 } }, { { scene.origin, 15 } } );
            fp3d_gpu_camera_math::camera camera;
            camera.pitch_degrees = 60.f;
            camera.eye_height = 2.f;
            camera.eye_south = 1.5f;
            camera.near_clip = fp3d_camera::near_clip;
            camera.far_clip = fp3d_camera::far_clip;
            const auto clip = fp3d_gpu_camera_math::clip_from_world( camera );
            REQUIRE( clip );
            fp3d_iris::frame_history history;
            const fp3d_camera::pose pose{ camera.yaw_degrees, camera.pitch_degrees,
                                         { camera.eye_east, camera.eye_height, camera.eye_south } };
            const auto frame = history.prepare( scene, pose, *clip, extent, extent, false,
                                               fp3d_iris::read_world_clock( calendar::turn_zero + 12_hours ),
                                               compiled.revision, brightness );
            REQUIRE( frame );
            auto uniforms = iris_scene_uniforms( *frame, fp3d_camera::near_clip, fp3d_camera::far_clip );
            if( graph.uses_shadow() ) {
                uniforms.merge( iris_shadow_uniforms( fp3d_gpu_camera_math::sun_shadow_clip_from_world(
                                    { 0.f, 1.f, 0.f }, {}, 96.f, graph.shadow_resolution() ), pose.eye ) );
            }
            prepared_world water_world;
            prepared_world weather_world;
            prepared_world glass_backdrop;
            fp3d_gpu::indexed_mesh mesh;
            fp3d_gpu::upload_buffer instances, backdrop_light;
            const auto block = graph.properties().materials.find( "block.properties" );
            const fp3d_iris::material_id_map materials( block == graph.properties().materials.end() ?
                    std::vector<fp3d_iris::material_rule>{} : block->second );
            if( test_water || test_weather ) {
                fp3d_geometry::quad_mesh_sink sink( water_world.geometry );
                struct { float left, top, right, bottom; } uv{ 0.f, 0.f, 1.f, 1.f };
                fp3d_geometry::floor_face( sink, -1.f, -1.f, 0.f, uv, .5f );
                if( test_weather ) {
                    std::vector<fp3d_geometry::draw_range> weather_ranges;
                    fp3d_geometry::primitive_mesh_sink weather_sink( water_world.geometry, weather_ranges );
                    weather_sink.begin( fp3d_geometry::primitive::quads );
                    weather_sink.point( -.85f, .45f, -.5f );
                    weather_sink.point( -.85f, .05f, -.5f );
                    weather_sink.point( -.55f, .05f, -.5f );
                    weather_sink.point( -.55f, .45f, -.5f );
                    weather_sink.end();
                }
                water_world.instances.resize( test_water_depth ? 3 : 2 );
                if( test_glass ) {
                    const auto first = static_cast<Uint32>( water_world.geometry.indices.size() );
                    for( int x = -4; x <= 4; ++x ) {
                        for( int y = -4; y <= 3; ++y ) {
                            fp3d_geometry::floor_face( sink, x, y, -.3f, uv, .5f );
                        }
                    }
                    const auto count = static_cast<Uint32>( water_world.geometry.indices.size() ) - first;
                    glass_backdrop.batches.push_back( { first, count, 1, 1 } );
                    glass_backdrop.batches.back().iris_terrain_material = -1;
                    glass_backdrop.batches.back().iris_terrain_solid = true;
                    glass_backdrop.opaque_batches = 1;
                    water_world.instances[1].tint = { .8f, .15f, .2f, 1.f };
                    water_world.instances.emplace_back().tint = { .12f, .65f, .22f, 1.f };
                    REQUIRE( stage_iris_terrain_lights( device.get(), { 0xf3u, 0xf3u, 0xf3u }, backdrop_light ) );
                }
                REQUIRE( mesh.initialize( device.get(), water_world.geometry, graph.uses_mesh_tangents() ) );
            }
            if( test_water ) {
                INFO( graph.water_fallback_reason() );
                REQUIRE( graph.uses_water() );
                if( test_glass ) {
                    water_world.batches.push_back( { 0, 6, 0, 1 } );
                    water_world.batches.back().iris_glass_material = fp3d_iris::glass_material_id( materials, "t_window" );
                    REQUIRE( water_world.batches.back().iris_glass_material );
                    water_world.batches.back().iris_glass_light = 0xf3u;
                    water_world.has_iris_glass = true;
                    water_world.blend_end = 1;
                    water_world.instances.front().tint[3] = .32f;
                } else {
                    water_world.reflective_batches = {
                        { { 0, 6, 0, 1 }, {}, reflective_surface::water_shallow, { 0xd8f8d8f8u } }
                    };
                }
                if( test_water_depth ) {
                    water_world.instances[2].offset[0] = 1.f;
                    water_world.reflective_batches.push_back(
                        { { 0, 6, 2, 1 }, {}, reflective_surface::water_shallow, { 0xb8d8b8d8u } } );
                }
            }
            if( test_weather ) {
                REQUIRE( graph.uses_weather() );
                water_world.instances[1].uv_rect = { .25f, .5f, .25f, .5f };
                weather_world.batches.push_back( { 6, 6, 1, 1 } );
                weather_world.batches.back().iris_weather = true;
                weather_world.blend_end = 1;
            }
            if( test_water || test_weather ) {
                REQUIRE( stage_instances( device.get(), water_world.instances, instances, false ) );
            }
            const world_meshes meshes{ mesh, nullptr, {}, instances.get() };
            fp3d_iris::scene_post::frame_slot slot;
            fp3d_iris::scene_post::frame_slot next_slot;
            bool upload_mesh = test_water || test_weather;
            float immersion_time = 1.f;
            bool retain_immersion_history = false;
            std::vector<float> backdrop_depth( extent * extent );
            std::vector<size_t> glass_pixels;
            const auto draw_frame = [&]( bool draw_water, bool draw_weather = false, float solid_depth = 1.f,
                                         std::vector<Uint16> *water_opacity = nullptr, bool use_previous = false ) {
                auto *command = SDL_AcquireGPUCommandBuffer( device.get() );
                REQUIRE( command );
                if( upload_mesh ) {
                    auto *upload = SDL_BeginGPUCopyPass( command );
                    REQUIRE( upload );
                    REQUIRE( mesh.record( upload ) );
                    REQUIRE( instances.record( upload ) );
                    if( test_glass ) {
                        REQUIRE( backdrop_light.record_delta( upload ) );
                    }
                    SDL_EndGPUCopyPass( upload );
                    upload_mesh = false;
                }
                constexpr SDL_FColor seed{ 1.f, 0.f, 1.f, 1.f };
                SDL_GPUColorTargetInfo color{};
                color.clear_color = test_glass ? SDL_FColor{ 1.f, 1.f, 1.f, 180.f / 255.f } : seed;
                color.load_op = SDL_GPU_LOADOP_CLEAR;
                color.store_op = SDL_GPU_STOREOP_STORE;
                color.texture = atlas.get();
                auto *clear = SDL_BeginGPURenderPass( command, &color, 1, nullptr );
                REQUIRE( clear );
                SDL_EndGPURenderPass( clear );
                color.texture = target.native_color();
                color.clear_color = seed;
                SDL_GPUDepthStencilTargetInfo depth{};
                depth.texture = target.depth();
                depth.clear_depth = solid_depth;
                depth.load_op = SDL_GPU_LOADOP_CLEAR;
                depth.store_op = SDL_GPU_STOREOP_STORE;
                depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
                depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
                clear = SDL_BeginGPURenderPass( command, &color, 1, &depth );
                REQUIRE( clear );
                SDL_EndGPURenderPass( clear );
                const auto empty_geometry = []( auto &&... ) { return true; };
                const auto bind_opaque = [&]( std::string_view name, const fp3d_iris::shader_layout &vertex,
                const fp3d_iris::shader_layout &fragment, const fp3d_iris::uniform_values &frame_values,
                fp3d_iris::graphics_stage &stage ) {
                    if( test_glass && name == graph.terrain_program( true ) ) {
                        const auto bound = bind_iris_opaque_draws( glass_backdrop, meshes, vertex, fragment,
                                           frame_values, stage, { backdrop_light.get(), nullptr }, graph, name );
                        INFO( bound.error );
                        REQUIRE( bound.error.empty() );
                        REQUIRE( bound.missing.empty() );
                        REQUIRE( stage.draws.size() == 1 );
                        return true;
                    }
                    if( !draw_weather || name != "gbuffers_weather" ) {
                        return true;
                    }
                    const auto bound = bind_iris_weather_draws( weather_world, meshes, vertex, frame_values, stage );
                    INFO( bound.error );
                    REQUIRE( bound.error.empty() );
                    if( !bound.missing.empty() ) {
                        return SDL_SetError( "Unbound Iris weather constant: %s", bound.missing.front().c_str() );
                    }
                    REQUIRE( stage.draws.size() == 1 );
                    return true;
                };
                const auto bind_water = [&]( const fp3d_iris::shader_layout &layout,
                const fp3d_iris::uniform_values &values, fp3d_iris::graphics_stage &stage ) {
                    if( !draw_water ) {
                        return true;
                    }
                    const auto result = bind_iris_water_draws( water_world, meshes, layout, materials, values, {}, stage,
                                        test_glass );
                    INFO( result.error );
                    INFO( ( result.missing.empty() ? "" : result.missing.front() ) );
                    REQUIRE( result.error.empty() );
                    REQUIRE( result.missing.empty() );
                    REQUIRE( stage.draws.size() == ( test_water_depth ? 2 : 1 ) );
                    if( test_glass ) {
                        CHECK( result.water_instances == 0 );
                    }
                    return true;
                };
                bool captured_depth = false;
                bool captured_weather = false;
                bool drew_background = false;
                bool water_uses_mips = false;
                std::string weather_image;
                std::array<std::string, 2> water_outputs;
                std::map<std::string, std::string> inherited_outputs;
                bool water_outputs_consumed = false;
                std::array<Uint32, trace_stages.size()> captured_trace{};
                const auto after_water = [&]( SDL_GPUTexture *, SDL_GPUTexture *water_depth, SDL_GPUTextureFormat ) {
                    SDL_GPUTextureRegion region{};
                    region.texture = water_depth;
                    region.w = region.h = extent;
                    region.d = 1;
                    const SDL_GPUTextureTransferInfo transfer{ readback.get(), image_bytes, extent, extent };
                    auto *pending = SDL_BeginGPUCopyPass( command );
                    REQUIRE( pending );
                    SDL_DownloadFromGPUTexture( pending, &region, &transfer );
                    SDL_EndGPUCopyPass( pending );
                    captured_depth = true;
                    return true;
                };
                const auto observe = [&]( const fp3d_iris::graph_pass &pass, const fp3d_iris::pack_graph_images &images ) {
                    if( test_water_background && pass.program == "gbuffers_water" ) {
                        water_uses_mips = !pass.mipmapped_inputs.empty();
                    }
                    if( test_immersion && pass.program == "final" ) {
                        const auto exposure = std::find_if( pass.vertex_reads.begin(), pass.vertex_reads.end(),
                        []( const std::string &name ) { return name.compare( 0, 10, "colortex6:" ) == 0; } );
                        REQUIRE( exposure != pass.vertex_reads.end() );
                        REQUIRE( images.specs.at( *exposure ).format == SDL_GPU_TEXTUREFORMAT_R16_FLOAT );
                        SDL_GPUTextureRegion region{};
                        region.texture = images.textures.images().at( *exposure );
                        region.x = region.y = extent / 2;
                        region.w = region.h = region.d = 1;
                        const SDL_GPUTextureTransferInfo transfer{ readback.get(), exposure_offset, 1, 1 };
                        auto *pending = SDL_BeginGPUCopyPass( command );
                        REQUIRE( pending );
                        SDL_DownloadFromGPUTexture( pending, &region, &transfer );
                        SDL_EndGPUCopyPass( pending );
                    }
                    if( trace_water ) {
                        const auto stage = std::find( trace_stages.begin(), trace_stages.end(), pass.program );
                        if( stage != trace_stages.end() ) {
                            const auto prefix = pass.program == "final" ? "display:" : "colortex1:";
                            const auto output = std::find_if( pass.writes.begin(), pass.writes.end(),
                            [prefix]( const std::string &name ) { return name.find( prefix ) == 0; } );
                            if( output != pass.writes.end() ) {
                                const auto index = static_cast<Uint32>( stage - trace_stages.begin() );
                                const auto &spec = images.specs.at( *output );
                                REQUIRE( spec.width == extent );
                                REQUIRE( spec.height == extent );
                                const auto texel = SDL_GPUTextureFormatTexelBlockSize( spec.format );
                                REQUIRE( texel > 0 );
                                captured_trace[index] = texel * extent * extent;
                                REQUIRE( captured_trace[index] <= trace_stride );
                                SDL_GPUTextureRegion region{};
                                region.texture = images.textures.images().at( *output );
                                region.w = region.h = extent;
                                region.d = 1;
                                const SDL_GPUTextureTransferInfo transfer{
                                    readback.get(), frame_bytes + index * trace_stride, extent, extent
                                };
                                auto *copy = SDL_BeginGPUCopyPass( command );
                                REQUIRE( copy );
                                SDL_DownloadFromGPUTexture( copy, &region, &transfer );
                                SDL_EndGPUCopyPass( copy );
                                if( draw_water ) {
                                    WARN( "Iris water trace stage " << pass.program << " writes " << *output );
                                }
                            }
                        }
                    }
                    if( water_opacity && pass.program == "gbuffers_water" ) {
                        const std::array<std::string_view, 2> buffers{ "colortex3:", "colortex13:" };
                        const std::array<SDL_GPUTextureFormat, 2> formats{
                            SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT
                        };
                        const std::array<Uint32, 2> offsets{ refraction_offset, translucency_offset };
                        auto *copy = SDL_BeginGPUCopyPass( command );
                        REQUIRE( copy );
                        for( size_t i = 0; i < buffers.size(); ++i ) {
                            const auto image = std::find_if( pass.writes.begin(), pass.writes.end(),
                            [&]( const std::string &name ) { return name.compare( 0, buffers[i].size(), buffers[i] ) == 0; } );
                            REQUIRE( image != pass.writes.end() );
                            const auto &spec = images.specs.at( *image );
                            REQUIRE( spec.format == formats[i] );
                            REQUIRE( spec.width == extent );
                            REQUIRE( spec.height == extent );
                            water_outputs[i] = *image;
                            SDL_GPUTextureRegion region{};
                            region.texture = images.textures.images().at( *image );
                            region.w = region.h = extent;
                            region.d = 1;
                            const SDL_GPUTextureTransferInfo transfer{ readback.get(), offsets[i], extent, extent };
                            SDL_DownloadFromGPUTexture( copy, &region, &transfer );
                        }
                        SDL_EndGPUCopyPass( copy );
                    }
                    if( water_opacity ) {
                        inherited_outputs.insert( pass.color_loads.begin(), pass.color_loads.end() );
                    }
                    if( water_opacity && pass.program == "composite1" ) {
                        for( const auto &image : water_outputs ) {
                            REQUIRE_FALSE( image.empty() );
                            INFO( image );
                            const auto reads_water_output = [&]( std::string input ) {
                                while( input != image ) {
                                    const auto predecessor = inherited_outputs.find( input );
                                    if( predecessor == inherited_outputs.end() ) {
                                        return false;
                                    }
                                    input = predecessor->second;
                                }
                                return true;
                            };
                            CHECK( std::any_of( pass.reads.begin(), pass.reads.end(), reads_water_output ) );
                        }
                        water_outputs_consumed = true;
                    }
                    if( draw_weather && pass.program == "composite1" ) {
                        CHECK( !weather_image.empty() );
                        CHECK( std::find( pass.reads.begin(), pass.reads.end(), weather_image ) != pass.reads.end() );
                    }
                    if( !draw_weather || pass.program != "gbuffers_weather" ) {
                        return true;
                    }
                    REQUIRE( pass.writes.size() == 1 );
                    weather_image = pass.writes.front();
                    const auto &spec = images.specs.at( pass.writes.front() );
                    REQUIRE( spec.format == SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT );
                    REQUIRE( spec.width == extent );
                    REQUIRE( spec.height == extent );
                    SDL_GPUTextureRegion region{};
                    region.texture = images.textures.images().at( pass.writes.front() );
                    region.w = region.h = extent;
                    region.d = 1;
                    const SDL_GPUTextureTransferInfo transfer{ readback.get(), 2 * image_bytes, extent, extent };
                    auto *pending = SDL_BeginGPUCopyPass( command );
                    REQUIRE( pending );
                    SDL_DownloadFromGPUTexture( pending, &region, &transfer );
                    SDL_EndGPUCopyPass( pending );
                    captured_weather = true;
                    return true;
                };
                auto &frame_slot = use_previous ? next_slot : slot;
                fp3d_iris::scene_post::water_background background;
                if( test_water_background && draw_water ) {
                    background = [&]( SDL_GPUTexture *color, SDL_GPUTexture *opaque_depth,
                    SDL_GPUTexture *water_depth, SDL_GPUTextureFormat ) {
                        REQUIRE( color );
                        REQUIRE( opaque_depth );
                        REQUIRE( water_depth );
                        CHECK( opaque_depth != water_depth );
                        drew_background = true;
                        return true;
                    };
                }
                const float clock = test_immersion ? immersion_time : use_previous ? 2.f : 1.f;
                const bool recorded = graph.record( command, target, frame_slot, clock, uniforms,
                                                    { atlas.get(), { target.color_format(), 1, 1 } },
                                                    bind_water,
                                                    test_water ? fp3d_iris::scene_post::water_overlays( after_water ) :
                                                    fp3d_iris::scene_post::water_overlays{},
                                                    background, bind_opaque, empty_geometry, use_previous ? &slot : nullptr,
                                                    trace_water || !use_previous || retain_immersion_history, observe );
                if( !recorded ) {
                    const std::string error = SDL_GetError();
                    SDL_CancelGPUCommandBuffer( command );
                    FAIL( "Iris compiled-stage subset frame: " << error );
                }
                CHECK( captured_depth == test_water );
                CHECK( captured_weather == draw_weather );
                if( test_water_background && draw_water ) {
                    CHECK( drew_background );
                    CHECK( water_uses_mips );
                }
                SDL_GPUTextureRegion source{};
                source.texture = target.native_color();
                source.w = source.h = extent;
                source.d = 1;
                const SDL_GPUTextureTransferInfo destination{ readback.get(), 0, extent, extent };
                auto *copy = SDL_BeginGPUCopyPass( command );
                REQUIRE( copy );
                SDL_DownloadFromGPUTexture( copy, &source, &destination );
                SDL_EndGPUCopyPass( copy );
                auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence( command );
                REQUIRE( fence );
                const bool finished = SDL_WaitForGPUFences( device.get(), true, &fence, 1 );
                SDL_ReleaseGPUFence( device.get(), fence );
                REQUIRE( finished );
                const auto *pixel = static_cast<const Uint8 *>( SDL_MapGPUTransferBuffer( device.get(),
                                    readback.get(), false ) );
                REQUIRE( pixel );
                size_t changed = 0;
                for( size_t i = 0; i < extent * extent * 4; i += 4 ) {
                    changed += pixel[i] != 255 || pixel[i + 1] != 0 || pixel[i + 2] != 255;
                }
                std::vector<Uint8> color_pixels( pixel, pixel + image_bytes );
                if( test_immersion ) {
                    color_pixels.insert( color_pixels.end(), pixel + exposure_offset,
                                         pixel + exposure_offset + sizeof( Uint16 ) );
                }
                if( trace_water ) {
                    for( size_t stage = 0; stage < captured_trace.size(); ++stage ) {
                        const auto bytes = captured_trace[stage];
                        if( !bytes ) {
                            continue;
                        }
                        const auto *start = pixel + frame_bytes + stage * trace_stride;
                        if( !draw_water ) {
                            trace_baseline[stage].assign( start, start + bytes );
                        } else {
                            REQUIRE( trace_baseline[stage].size() == bytes );
                            const auto texel = bytes / ( extent * extent );
                            size_t different = 0, nonzero = 0;
                            for( size_t i = 0; i < bytes; i += texel ) {
                                different += std::memcmp( start + i, trace_baseline[stage].data() + i, texel ) != 0;
                                nonzero += std::any_of( start + i, start + i + texel, []( Uint8 v ) { return v != 0; } );
                            }
                            WARN( "Iris water trace " << trace_stages[stage] << ": changed=" << different <<
                                  " nonzero=" << nonzero );
                        }
                    }
                }
                if( test_water ) {
                    glass_pixels.clear();
                    size_t covered = 0;
                    size_t gaps = 0;
                    Uint32 end_of_span = 0;
                    for( size_t i = image_bytes; i < 2 * image_bytes; i += sizeof( float ) ) {
                        float depth_value;
                        std::memcpy( &depth_value, pixel + i, sizeof( depth_value ) );
                        const auto x = static_cast<Uint32>( ( i - image_bytes ) / sizeof( float ) % extent );
                        if( x == 0 ) {
                            end_of_span = 0;
                        }
                        const size_t position = ( i - image_bytes ) / sizeof( float );
                        if( test_glass && !draw_water ) {
                            backdrop_depth[position] = depth_value;
                        }
                        const float background = test_glass ? backdrop_depth[position] : solid_depth;
                        if( std::isfinite( depth_value ) && depth_value >= 0.f && depth_value < background - 1e-6f ) {
                            ++covered;
                            if( test_glass ) {
                                glass_pixels.push_back( i - image_bytes );
                            }
                            if( end_of_span ) {
                                gaps += x - end_of_span;
                            }
                            end_of_span = x + 1;
                        }
                    }
                    WARN( "Iris gbuffers_water depth coverage: " << covered << " pixels, water=" << draw_water );
                    CHECK( ( draw_water ? covered > 0 : covered == 0 ) );
                    if( test_water_depth && draw_water ) {
                        WARN( "Iris adjacent water depth gaps: " << gaps << ", opaque depth=" << solid_depth );
                        CHECK( gaps == 0 );
                    }
                }
                if( captured_weather ) {
                    size_t covered = 0;
                    for( size_t i = 2 * image_bytes; i < 4 * image_bytes; i += 8 ) {
                        Uint16 alpha;
                        std::memcpy( &alpha, pixel + i + 6, sizeof( alpha ) );
                        covered += alpha != 0;
                    }
                    WARN( "Iris weather attachment has coverage at " << covered << " pixels" );
                    CHECK( covered > 0 );
                }
                if( water_opacity ) {
                    CHECK( water_outputs_consumed );
                    size_t refraction_count = 0;
                    water_opacity->resize( extent * extent );
                    for( size_t i = 0; i < water_opacity->size(); ++i ) {
                        const auto *refraction = pixel + refraction_offset + 4 * i;
                        refraction_count += refraction[0] || refraction[1] || refraction[2] || refraction[3];
                        std::memcpy( &(*water_opacity)[i], pixel + translucency_offset + 8 * i + 6,
                                     sizeof( Uint16 ) );
                    }
                    WARN( "Iris water refraction data pixels: " << refraction_count );
                    CHECK( refraction_count > 0 );
                }
                SDL_UnmapGPUTransferBuffer( device.get(), readback.get() );
                WARN( "Iris compiled-stage subset frame: " << changed << " pixels written by final" );
                CHECK( changed == extent * extent );
                return color_pixels;
            };
            const float water_background_depth = std::getenv( "CATA_IRIS_TEST_FINITE_WATER" ) ? .99f : 1.f;
            if( test_glass ) {
                draw_frame( false, false, .99f );
                const auto red = draw_frame( true, false, .99f, nullptr, true );
                const auto coverage = glass_pixels;
                glass_backdrop.batches.front().first_instance = 2;
                draw_frame( false, false, .99f );
                const auto green = draw_frame( true, false, .99f, nullptr, true );
                REQUIRE_FALSE( coverage.empty() );
                CHECK( coverage == glass_pixels );
                const size_t visible = std::count_if( coverage.begin(), coverage.end(), [&]( size_t index ) {
                    return red[index] > green[index] && red[index + 1] < green[index + 1];
                } );
                WARN( "Iris glass preserved background color at " << visible << "/" << coverage.size() << " pixels" );
                CHECK( visible > coverage.size() / 2 );
                return;
            }
            if( test_immersion ) {
                const auto exposure = [&]( const std::vector<Uint8> &bytes ) {
                    Uint16 amount = 0;
                    std::memcpy( &amount, bytes.data() + image_bytes, sizeof( amount ) );
                    return amount;
                };
                history.presented( *frame );
                draw_frame( false, false, .99f );
                immersion_time = 3.f;
                retain_immersion_history = true;
                const auto warm = exposure( draw_frame( false, false, .99f, nullptr, true ) );
                std::swap( slot, next_slot );
                scene.player_underwater = true;
                auto submerged_camera = camera;
                submerged_camera.eye_height -= 2.f;
                const auto submerged_clip = fp3d_gpu_camera_math::clip_from_world( submerged_camera );
                REQUIRE( submerged_clip );
                auto submerged_pose = pose;
                submerged_pose.eye.height = submerged_camera.eye_height;
                const auto immersed = history.prepare( scene, submerged_pose, *submerged_clip, extent, extent,
                                      false, frame->clock, compiled.revision, brightness );
                REQUIRE( immersed );
                REQUIRE( immersed->previous );
                CHECK( immersed->previous->eye_in_water == 0 );
                CHECK( immersed->current.eye_in_water == 1 );
                CHECK( immersed->frame_counter == 1 );
                uniforms = iris_scene_uniforms( *immersed, camera.near_clip, camera.far_clip );
                immersion_time += .025f;
                retain_immersion_history = false;
                const auto reset = exposure( draw_frame( false, false, .99f, nullptr, true ) );
                retain_immersion_history = immersed->previous.has_value();
                const auto retained = exposure( draw_frame( false, false, .99f, nullptr, true ) );
                WARN( "Iris exposure half bits before dive=" << warm << ", cleared=" << reset <<
                      ", retained=" << retained );
                CHECK( warm >= 0x3800 );
                CHECK( retained >= 0x3800 );
                CHECK( retained > reset );
                return;
            }
            if( test_water_background ) {
                draw_frame( true, false, water_background_depth );
                return;
            }
            if( trace_water ) {
                // Prime both comparisons with the same exposure/history frame.
                draw_frame( false, false, water_background_depth );
            }
            const auto baseline = draw_frame( false, false, water_background_depth, nullptr, trace_water );
            if( std::getenv( "CATA_IRIS_TEST_MIPMAPS" ) ) {
                CHECK( slot.mip_images.size() == 1 );
                CHECK( slot.mip_images.count( "colortex1" ) == 1 );
                const std::array<Uint8, 4> expected{ 128, 128, 191, 255 };
                size_t matching = 0;
                for( size_t index = 0; index < baseline.size(); index += expected.size() ) {
                    matching += std::equal( expected.begin(), expected.end(), baseline.begin() + index,
                    []( Uint8 want, Uint8 actual ) {
                        return std::abs( static_cast<int>( want ) - actual ) <= 1;
                    } );
                }
                WARN( "Iris mipmap samples matched " << matching << " pixels" );
                CHECK( matching == extent * extent );
            }
            if( std::getenv( "CATA_IRIS_TEST_DISCARD_PAIR" ) ) {
                const auto &inactive = compiled.inactive_graphics_programs;
                CHECK( std::find( inactive.begin(), inactive.end(), "gbuffers_skybasic" ) != inactive.end() );
                if( std::getenv( "CATA_IRIS_TEST_COMPUTE_COLOR" ) ) {
                    CHECK( inactive.size() == 1 );
                } else if( std::getenv( "CATA_IRIS_TEST_LARGE_FRAME" ) ) {
                    CHECK( std::find( inactive.begin(), inactive.end(), "gbuffers_clouds" ) != inactive.end() );
                }
            }
            if( std::getenv( "CATA_IRIS_TEST_COMPUTE_COLOR" ) ) {
                REQUIRE( whole_pack );
                if( std::getenv( "CATA_IRIS_TEST_READ_WRITE" ) ) {
                    const auto stage = std::find_if( compiled.stages.begin(), compiled.stages.end(),
                    []( const auto &entry ) { return entry.program == "deferred4_a"; } );
                    REQUIRE( stage != compiled.stages.end() );
                    REQUIRE( stage->layout.compute );
                    const auto &images = stage->layout.compute->write_images;
                    REQUIRE( images.size() == 2 );
                    CHECK( images[0].name == "colorimg4" );
                    CHECK( images[0].read_write );
                    CHECK( images[1].name == "colorimg8" );
                    CHECK_FALSE( images[1].read_write );
                }
                const std::array<Uint8, 4> expected{ 128, 64, 192, 255 };
                size_t matching = 0;
                for( size_t i = 0; i < baseline.size(); i += expected.size() ) {
                    matching += std::equal( expected.begin(), expected.end(), baseline.begin() + i,
                    []( Uint8 reference, Uint8 actual ) {
                        return std::abs( static_cast<int>( reference ) - actual ) <= 1;
                    } );
                }
                WARN( "Iris ordered compute and graphics color matched " << matching << " pixels" );
                CHECK( matching == extent * extent );
            }
            if( test_custom_images ) {
                REQUIRE( slot.images );
                const auto &specs = slot.images->specs;
                const auto &volume = specs.at( "customImage/volume:0" );
                CHECK( volume.type == SDL_GPU_TEXTURETYPE_3D );
                CHECK( volume.width == 4 );
                CHECK( volume.height == 4 );
                CHECK( volume.depth == 4 );
                const auto &relative = specs.at( "customImage/relativeImage:0" );
                CHECK( relative.type == SDL_GPU_TEXTURETYPE_2D );
                CHECK( relative.width == extent / 2 );
                CHECK( relative.height == extent / 4 );
            }
            if( test_custom_images || test_storage_buffers ) {
                if( test_storage_buffers ) {
                    REQUIRE( slot.storage_buffers.size() == 3 );
                    CHECK( slot.storage_buffers.at( 2 ).size == 16 );
                    CHECK( slot.storage_buffers.at( 4 ).size == 4 * ( extent / 2 ) * ( extent / 4 ) );
                    CHECK( slot.storage_buffers.at( 7 ).size == 16 );
                }
                const auto history_frame = draw_frame( false, false, 1.f, nullptr, true );
                if( test_storage_buffers ) {
                    REQUIRE( next_slot.storage_buffers.size() == slot.storage_buffers.size() );
                    for( const auto &[index, resource] : slot.storage_buffers ) {
                        CHECK( next_slot.storage_buffers.at( index ).buffer == resource.buffer );
                    }
                }
                const std::array<Uint8, 4> expected{ 159, 64, 192, 255 };
                size_t matching = 0;
                for( size_t i = 0; i < history_frame.size(); i += expected.size() ) {
                    matching += std::equal( expected.begin(), expected.end(), history_frame.begin() + i,
                    []( Uint8 reference, Uint8 actual ) {
                        return std::abs( static_cast<int>( reference ) - actual ) <= 1;
                    } );
                }
                WARN( "Iris persistent resources across frames matched " << matching << " pixels" );
                CHECK( matching == extent * extent );
            }
            if( test_water ) {
                const auto water = draw_frame( true, false, water_background_depth, nullptr, trace_water );
                size_t changed = 0;
                for( size_t i = 0; i < image_bytes; i += 4 ) {
                    changed += std::memcmp( water.data() + i, baseline.data() + i, 4 ) != 0;
                }
                WARN( "Iris water changed " << changed << " final pixels" );
                CHECK( changed > 0 );
            }
            if( test_water_depth ) {
                std::vector<Uint16> near_opacity;
                std::vector<Uint16> far_opacity;
                const auto near_background = draw_frame( false, false, .97f );
                const auto near_water = draw_frame( true, false, .97f, &near_opacity );
                const auto far_background = draw_frame( false, false, .99f );
                const auto far_water = draw_frame( true, false, .99f, &far_opacity );
                REQUIRE( near_opacity.size() == far_opacity.size() );
                size_t stronger_absorption = 0;
                for( size_t i = 0; i < near_opacity.size(); ++i ) {
                    // Nonnegative finite binary16 values retain numeric order.
                    stronger_absorption += near_opacity[i] > 0 && far_opacity[i] > near_opacity[i] &&
                                           far_opacity[i] <= 0x3c00;
                }
                WARN( "Iris water opacity increased over the deeper background at " << stronger_absorption << " pixels" );
                CHECK( stronger_absorption > 0 );
                size_t depth_sensitive = 0;
                for( size_t i = 0; i < image_bytes; i += 4 ) {
                    bool differs = false;
                    for( size_t c = 0; c < 3; ++c ) {
                        const size_t channel = i + c;
                        const int near_delta = int( near_water[channel] ) - near_background[channel];
                        const int far_delta = int( far_water[channel] ) - far_background[channel];
                        differs |= std::abs( near_delta - far_delta ) > 2;
                    }
                    depth_sensitive += differs && std::memcmp( near_water.data() + i, near_background.data() + i, 4 ) &&
                                       std::memcmp( far_water.data() + i, far_background.data() + i, 4 );
                }
                WARN( "Iris water output at both depths changed with opaque background distance: " << depth_sensitive );
                CHECK( depth_sensitive > 0 );
            }
            if( test_weather ) {
                const auto dry = draw_frame( false, false, .999f );
                const auto weather = draw_frame( false, true, .999f );
                size_t changed = 0;
                for( size_t i = 0; i < image_bytes; i += 4 ) {
                    changed += std::memcmp( weather.data() + i, dry.data() + i, 4 ) != 0;
                }
                WARN( "Iris weather changed " << changed << " final pixels" );
                CHECK( changed > 0 );
            }
        }
    }
    REQUIRE( choose( "off" ) );
}

TEST_CASE( "fp3d_iris_camera_transition_discards_screen_history", "[fp3d][iris_camera_transition]" )
{
    const fp3d_snapshot::scene_snapshot snapshot{};
    const fp3d_camera::pose camera{};
    const fp3d_gpu_camera_math::matrix4 clip{};
    const fp3d_iris::world_clock clock{};
    constexpr std::uint64_t epoch = 1;
    // A transition can retain the same visual overhead flag for its entire
    // duration. The first settled frame must not sample the transition's history.
    fp3d_iris::frame_history camera_cut_history;
    const auto stable = camera_cut_history.prepare( snapshot, camera, clip, 64, 1,
                        true, clock, epoch );
    REQUIRE( stable );
    camera_cut_history.presented( *stable );
    for( int step = 0; step < 3; ++step ) {
        const auto moving = camera_cut_history.prepare( snapshot, camera, clip, 64, 1,
                            true, clock, epoch, {}, 0.f, true );
        REQUIRE( moving );
        CHECK_FALSE( moving->previous );
        CHECK( moving->frame_counter == 0 );
        camera_cut_history.presented( *moving );
    }
    const auto settled = camera_cut_history.prepare( snapshot, camera, clip, 64, 1,
                         true, clock, epoch );
    REQUIRE( settled );
    CHECK_FALSE( settled->previous );
    camera_cut_history.presented( *settled );
    const auto next = camera_cut_history.prepare( snapshot, camera, clip, 64, 1,
                      true, clock, epoch );
    REQUIRE( next );
    CHECK( next->previous.has_value() );
    CHECK( next->frame_counter == 1 );

}

TEST_CASE( "fp3d_iris_fast_camera_rotation_invalidates_screen_history",
           "[fp3d][iris_camera_transition]" )
{
    fp3d_snapshot::scene_snapshot scene;
    fp3d_iris::frame_history history;
    fp3d_camera::pose camera{};
    const auto prepare = [&]() {
        return history.prepare( scene, camera, {}, 1920, 1080, false, {}, 1 );
    };
    camera.yaw = 358.f;
    const auto first = prepare();
    REQUIRE( first );
    history.presented( *first );
    camera.yaw = 2.f;
    const auto wrap = prepare();
    REQUIRE( wrap );
    CHECK( wrap->previous.has_value() );
    history.presented( *wrap );
    camera.yaw = 32.f;
    const auto rapid = prepare();
    REQUIRE( rapid );
    CHECK_FALSE( rapid->previous );
    CHECK( rapid->frame_counter == 0 );
    history.presented( *rapid );
    camera.pitch = -20.f;
    const auto vertical = prepare();
    REQUIRE( vertical );
    CHECK_FALSE( vertical->previous );
    history.presented( *vertical );
    camera.yaw = 34.f;
    camera.pitch = -21.f;
    const auto recovered = prepare();
    REQUIRE( recovered );
    CHECK( recovered->previous.has_value() );
    CHECK( recovered->frame_counter == 1 );
    history.presented( *recovered );
    camera.yaw = 43.f;
    camera.pitch = -30.f;
    const auto combined = prepare();
    REQUIRE( combined );
    CHECK_FALSE( combined->previous );
}

TEST_CASE( "fp3d_iris_compiles_current_selection_in_background", "[.][iris_background_compile]" )
{
    using namespace fp3d_shaderpacks;
    const char *folder = std::getenv( "CATA_IRIS_TEST_PACK_ROOT" );
    REQUIRE( folder );
    REQUIRE( std::filesystem::u8path( directory() ) == std::filesystem::u8path( folder ) );
    struct compiler_scope {
        ~compiler_scope() {
            choose( "off" );
            stop_iris_compilation();
        }
    } compiler;
    REQUIRE( choose( "composite-test" ) );
    const auto first = poll_iris_compilation().revision;
    REQUIRE( poll_iris_compilation().running );
    REQUIRE( choose( "off" ) );
    CHECK_FALSE( poll_iris_compilation().running );
    CHECK( poll_iris_compilation().stages.empty() );
    REQUIRE( choose( "composite-test" ) );
    const auto latest = poll_iris_compilation().revision;
    CHECK( latest != first );
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 20 );
    while( poll_iris_compilation().running && std::chrono::steady_clock::now() < deadline ) {
        SDL_Delay( 10 );
    }
    const auto &compiled = poll_iris_compilation();
    CHECK_FALSE( compiled.running );
    CHECK( compiled.revision == latest );
    INFO( ( compiled.diagnostics.empty() ? "No diagnostics" : compiled.diagnostics.front() ) );
    REQUIRE( compiled.diagnostics.empty() );
    REQUIRE( compiled.water_diagnostics.empty() );
    const bool shadow_replay = std::getenv( "CATA_IRIS_TEST_SHADOW_REPLAY" ) != nullptr;
    REQUIRE( compiled.stages.size() == ( shadow_replay ? 41 : 38 ) );
    if( shadow_replay ) {
        CHECK( std::count_if( compiled.stages.begin(), compiled.stages.end(), []( const auto &stage ) {
            return stage.layout.compute && stage.layout.compute->shadow_replay_buffers;
        } ) == 2 );
    }
    for( const auto &stage : compiled.stages ) {
        CHECK( ( stage.program == "gbuffers_water" || stage.program == "composite2" || stage.program == "composite10" ||
                 stage.program == "deferred2" || stage.program == "deferred10" || fp3d_shaderpacks::is_iris_terrain_program( stage.program ) ||
                 fp3d_shaderpacks::is_iris_model_program( stage.program ) ||
                 fp3d_shaderpacks::is_iris_shadow_program( stage.program ) || stage.program == "shadowcomp" || stage.program == "final" ) );
        CHECK( fp3d_iris::load_compiled_shader( stage.bytecode, stage.cache_key ).error.empty() );
        CHECK( stage.layout.target_directive.has_value() == ( stage.stage == "frag" ) );
    }
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    struct video_scope {
        ~video_scope() {
            SDL_QuitSubSystem( SDL_INIT_VIDEO );
        }
    } video;
    std::unique_ptr<SDL_GPUDevice, decltype( &SDL_DestroyGPUDevice )> device(
        SDL_CreateGPUDevice( SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_DXBC, true,
                             "direct3d12" ), SDL_DestroyGPUDevice );
    REQUIRE( device );
    std::unique_ptr<SDL_Renderer, decltype( &SDL_DestroyRenderer )> renderer(
        SDL_CreateGPURenderer( device.get(), nullptr ), SDL_DestroyRenderer );
    REQUIRE( renderer );
    fp3d_gpu::scene_target target;
    REQUIRE( target.initialize( renderer.get(), 64, 1, true ) );
    auto atlas = fp3d_iris::create_graph_texture( device.get(), { target.color_format(), 1, 1 },
                 SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER );
    REQUIRE( atlas );
    fp3d_iris::scene_post post;
    fp3d_iris::scene_post::frame_slot slot;
    const bool loaded = post.update( device.get(), compiled );
    INFO( SDL_GetError() );
    REQUIRE( loaded );
    auto *command = SDL_AcquireGPUCommandBuffer( device.get() );
    REQUIRE( command );
    using namespace fp3d_gpu_world_qa;
    resources native_pipelines( device.get() );
    native_pipelines.vs = shader( device.get(), fp3d_gpu_shader_bytes::base_vertex,
                                  sizeof( fp3d_gpu_shader_bytes::base_vertex ), true, 1, 0 );
    native_pipelines.fs = shader( device.get(), fp3d_gpu_shader_bytes::base_fragment,
                                  sizeof( fp3d_gpu_shader_bytes::base_fragment ), false, 1, 6 );
    REQUIRE( initialize_scene_pipelines( native_pipelines.pipelines, device.get(),
                                         native_pipelines.vs, native_pipelines.fs ) );
    prepared_world world;
    world.camera.elements = { 1,0,0,0, 0,0,2,0, 0,1,0,.5f, 0,0,0,1 };
    fp3d_geometry::quad_mesh_sink sink( world.geometry );
    struct { float left, top, right, bottom; } uv{ 0, 0, 1, 1 };
    fp3d_geometry::floor_face( sink, 0, 0, 0, uv, .5f );
    fp3d_gpu::indexed_mesh mesh;
    REQUIRE( mesh.initialize( device.get(), world.geometry, post.uses_mesh_tangents() ) );
    world.instances.resize( 8 );
    world.instances[6].offset = { -.5f, .35f, 0.f, 2.f };
    world.instances[7].offset = { .5f, .3f, 0.f, 2.f };
    world.instances[5].offset = { -.5f, .45f, 0.f, 2.f };
    world.instances[4].offset = { .5f, .4f, 0.f, 2.f };
    world.instances[0].offset[0] = -.5f;
    world.instances[1].offset[0] = .5f;
    world.instances[2].offset = { -.5f, -.25f, 0, 2 };
    world.instances[3].offset = { .5f, .25f, 0, 2 };
    world.instances[2].tint = world.instances[3].tint = { 1, 0, 0, .5f };
    world.reflective_batches = {
        { { 0, 6, 0, 1 }, {}, reflective_surface::water_shallow, {}, 10002 },
        { { 0, 6, 1, 1 }, {}, reflective_surface::water_deep, {}, 10003 }
    };
    world.batches = { { 0, 6, 0, 2, false, false, true }, { 0, 6, 4, 1, false, false, false, 48, true },
        { 0, 6, 5, 1, false, false, false, 48 },
        { 0, 6, 6, 1, false, false, false, {}, false, iris_caster::block, 77 },
        { 0, 6, 7, 1, false, false, false, {}, false, iris_caster::entity, 33, 91 },
        { 0, 6, 6, 1, false, false, false, {}, false, iris_caster::block, {}, -1, true },
        { 0, 6, 2, 1, false, false, false, {}, false, iris_caster::entity }, { 0, 6, 3, 1 }
    };
    world.opaque_batches = world.badge_end = 6;
    world.blend_end = 8;
    const tripoint_abs_ms origin( 12, 18, 0 );
    const auto left = origin + tripoint_rel_ms( -1, 0, 0 );
    assign_iris_water_lights( world, origin, { { left, 4 }, { origin, 12 } },
    { { left, 2 }, { origin, 10 } } );
    CHECK( world.reflective_batches[0].iris_lights == std::vector<std::uint32_t>{ 0x34113411u } );
    CHECK( world.reflective_batches[1].iris_lights == std::vector<std::uint32_t>{ 0x33343334u } );
    // Keep the composite's pixel fixture flat after checking the corner sampler.
    world.reflective_batches[0].iris_lights = { 0x24242424u };
    world.reflective_batches[1].iris_lights = { 0xacacacacu };
    assign_iris_terrain_lights( world, origin, { { left, 4 }, { origin, 12 } },
    { { left, 2 }, { origin, 10 } } );
    REQUIRE( world.iris_terrain_lights[0].size() == 8 );
    CHECK( world.iris_terrain_lights[0][4] == 0xac );
    // Resident offsets are anchored and the GPU stream starts with fixed pages.
    prepared_world resident;
    resident.resident_to_scene = { -128.f, 0.f, -64.f };
    std::vector<fp3d_gpu::mesh_instance> pages( 2 );
    pages[1].offset = { 127.f, fp3d_camera::floor_height, 64.f, 0.f };
    resident.resident_pages = std::make_shared<const std::vector<fp3d_gpu::mesh_instance>>( pages );
    resident.resident_instances.resize( 1 );
    resident.resident_instances[0].offset = { 128.f, 0.f, 64.f, 0.f };
    resident.batches = { { 0, 6, 1, 1, true, true, false, 48 }, { 0, 6, 2, 1, true, false, false, 48 } };
    resident.opaque_batches = 2;
    const auto upper_left = left + tripoint_rel_ms::above;
    assign_iris_terrain_lights( resident, origin, { { upper_left, 2 }, { origin, 12 } },
    { { upper_left, 15 }, { origin, 10 } } );
    CHECK( resident.iris_terrain_lights[1] == std::vector<Uint32>{ 0, 0xf2, 0xac } );
    fp3d_gpu::upload_buffer instances;
    fp3d_gpu::upload_buffer terrain_light;
    REQUIRE( stage_iris_terrain_lights( device.get(), world.iris_terrain_lights[0], terrain_light ) );
    REQUIRE( stage_instances( device.get(), world.instances, instances, false ) );
    REQUIRE( stage_draws( device.get(), world, native_pipelines.draw_commands ) );
    auto *upload = SDL_BeginGPUCopyPass( command );
    REQUIRE( upload );
    REQUIRE( mesh.record( upload ) );
    REQUIRE( instances.record( upload ) );
    REQUIRE( terrain_light.record_delta( upload ) );
    REQUIRE( native_pipelines.draw_commands.record( upload ) );
    SDL_EndGPUCopyPass( upload );
    SDL_GPUColorTargetInfo attachment{};
    attachment.texture = atlas.get();
    attachment.clear_color = { 1.f, 1.f, 1.f, 1.f };
    attachment.load_op = SDL_GPU_LOADOP_CLEAR;
    attachment.store_op = SDL_GPU_STOREOP_STORE;
    auto *atlas_pass = SDL_BeginGPURenderPass( command, &attachment, 1, nullptr );
    REQUIRE( atlas_pass );
    SDL_EndGPURenderPass( atlas_pass );
    attachment.texture = target.native_color();
    attachment.clear_color = { .125f, .125f, .125f, 1.f };
    attachment.load_op = SDL_GPU_LOADOP_CLEAR;
    attachment.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = target.depth();
    depth.clear_depth = 1.f;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_STORE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    auto *native = SDL_BeginGPURenderPass( command, &attachment, 1, &depth );
    REQUIRE( native );
    SDL_EndGPURenderPass( native );
    const fp3d_iris::material_id_map materials( post.properties().materials.at( "block.properties" ) );
    const world_meshes meshes{ mesh, nullptr, {}, instances.get() };
    const auto bind = [&]( const fp3d_iris::shader_layout &layout,
                           const fp3d_iris::uniform_values &values, fp3d_iris::graphics_stage &stage ) {
        const auto result = bind_iris_water_draws( world, meshes, layout, materials, values, {}, stage );
        return result.error.empty() && result.missing.empty();
    };
    constexpr auto hdr = SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT;
    scene_pipelines hdr_pipelines;
    REQUIRE( initialize_scene_pipelines( hdr_pipelines, device.get(), native_pipelines.vs,
                                         native_pipelines.fs, hdr ) );
    const auto draw_glass = [&]( SDL_GPUTexture *color, SDL_GPUTexture *water_depth,
    SDL_GPUTextureFormat format ) {
        CHECK( format == hdr );
        return record_world( command, target, world, atlas.get(), hdr_pipelines, meshes,
                             instances.get(), native_pipelines.draw_commands.get(), {}, nullptr, false,
                             nullptr, nullptr, nullptr, nullptr, false, { color, water_depth } );
    };
    fp3d_gpu::textured_pipeline behind_water;
    REQUIRE( initialize_behind_water( device.get(), behind_water, hdr ) );
    const auto draw_refracted_glass = [&]( SDL_GPUTexture *color, SDL_GPUTexture *opaque_depth,
    SDL_GPUTexture *water_depth, SDL_GPUTextureFormat format ) {
        CHECK( format == hdr );
        CHECK( color == slot.images->textures.images().at( "colortex0:4" ) );
        CHECK( color != target.native_color() );
        CHECK( opaque_depth == slot.images->textures.images().at( "depthtex0:6" ) );
        CHECK( opaque_depth != target.depth() );
        CHECK( opaque_depth != water_depth );
        return record_world( command, target, world, atlas.get(), native_pipelines.pipelines, meshes,
                             instances.get(), native_pipelines.draw_commands.get(), {}, nullptr, false,
                             nullptr, nullptr, nullptr, nullptr, false,
                             { color, opaque_depth, water_depth, &behind_water } );
    };
    const auto bind_opaque = [&]( std::string_view name, const fp3d_iris::shader_layout &layout,
                                  const fp3d_iris::shader_layout &fragment, const fp3d_iris::uniform_values &values,
                                  fp3d_iris::graphics_stage &stage ) {
        const auto result = bind_iris_opaque_draws( world, meshes, layout, fragment, values, stage,
                            { terrain_light.get(), nullptr }, post, name );
        INFO( result.error );
        INFO( ( result.missing.empty() ? "" : result.missing.front() ) );
        REQUIRE( result.error.empty() );
        REQUIRE( result.missing.empty() );
        const std::map<std::string_view, Uint32> first_instances{
            { "gbuffers_terrain_solid", 4 }, { "gbuffers_terrain_cutout", 5 },
            { "gbuffers_block", 6 }, { "gbuffers_entities", 7 }, { "gbuffers_basic", 6 }
        };
        const auto first = first_instances.find( name );
        if( first == first_instances.end() ) {
            CHECK( stage.draws.empty() );
        } else {
            REQUIRE( stage.draws.size() == 1 );
            CHECK( stage.draws.front().first_instance == first->second );
        }
        return true;
    };
    const auto bind_shadow = [&]( std::string_view name, const fp3d_iris::shader_layout &layout,
                                  const fp3d_iris::uniform_values &values, fp3d_iris::graphics_stage &stage ) {
        const auto bound = bind_iris_shadow_draws( world, meshes, layout, values, stage, post, name, 10001 );
        const std::map<std::string_view, std::vector<Uint32>> expected{
            { "shadow_solid", { 4 } }, { "shadow_cutout", { 5 } },
            { "shadow_block", { 6, 6 } }, { "shadow_entities", { 7 } },
            { "shadow", {} }, { "shadow_water", { 0, 1 } },
            { "shadow_translucent_block", {} }, { "shadow_translucent_entities", { 2 } },
            { "shadow_translucent_geometry", { 3 } }
        };
        std::vector<Uint32> draws;
        for( const auto &draw : stage.draws ) {
            draws.push_back( draw.first_instance );
        }
        CHECK( draws == expected.at( name ) );
        return bound.error.empty() && bound.missing.empty();
    };
    REQUIRE( post.uses_water() );
    REQUIRE( post.uses_opaque_geometry() );
    REQUIRE( post.uses_shadow() );
    CHECK( post.shadow_resolution() == 32 );
    const fp3d_gpu_camera_math::matrix4 shadow_clip{ { 1,0,0,0, 0,0,2,0, 0,1,0,.5f, 0,0,0,1 } };
    fp3d_iris::frame_history history;
    fp3d_snapshot::scene_snapshot snapshot;
    snapshot.origin = tripoint_abs_ms( -18000000, 18, -2 );
    snapshot.weather.particles = fp3d_weather::precipitation::rain;
    snapshot.weather.intensity = .625f;
    snapshot.player_underwater = true;
    snapshot.sky.sun_x = .3f;
    snapshot.sky.sun_y = -.4f;
    snapshot.sky.sun_z = 0.f;
    auto frame_clip = world.camera;
    frame_clip.elements[13] = 1.f;
    auto prior_clip = frame_clip;
    prior_clip.elements[3] = .25f;
    fp3d_camera::pose camera{};
    camera.eye.x = -.25f;
    camera.eye.height = 1.5f;
    camera.eye.y = -.125f;
    const auto noon = fp3d_iris::read_world_clock( calendar::turn_zero + 3_days + 12_hours );
    const auto dawn = calendar::turn_zero + 3_days + 6_hours;
    const auto before_dawn = fp3d_iris::read_world_clock( dawn - 1_seconds );
    const auto at_dawn = fp3d_iris::read_world_clock( dawn );
    CHECK( before_dawn.world_time == 23999 );
    CHECK( before_dawn.world_day + 1 == at_dawn.world_day );
    CHECK( at_dawn.world_time == 0 );
    const auto prior = history.prepare( snapshot, camera, prior_clip, 64, 1, false, noon, latest );
    REQUIRE( prior );
    CHECK( prior->frame_counter == 0 );
    history.presented( *prior );
    camera.eye.x = .125f;
    const auto frame = history.prepare( snapshot, camera, frame_clip, 64, 1, false, noon, latest );
    REQUIRE( frame );
    REQUIRE( frame->previous );
    CHECK( frame->frame_counter == 1 );
    const auto restarted = history.prepare( snapshot, camera, world.camera, 64, 1, false, {}, latest + 1 );
    REQUIRE( restarted );
    CHECK_FALSE( restarted->previous );
    CHECK( restarted->frame_counter == 0 );
    auto shifted = snapshot;
    shifted.origin += tripoint_rel_ms::east;
    auto shifted_camera = camera;
    shifted_camera.eye.x -= 1.f;
    const auto rebased = history.prepare( shifted, shifted_camera, world.camera, 64, 1, false, {}, latest );
    REQUIRE( rebased );
    REQUIRE( rebased->previous );
    CHECK( rebased->frame_counter == 1 );
    CHECK( rebased->previous->map_origin == prior->current.map_origin );
    auto distant = shifted;
    distant.origin += tripoint_rel_ms( 40, 0, 0 );
    const auto teleported = history.prepare( distant, shifted_camera, world.camera, 64, 1, false, {},
                                            latest );
    REQUIRE( teleported );
    CHECK_FALSE( teleported->previous );
    CHECK( teleported->frame_counter == 0 );
    const auto rebased_values = fp3d_iris::native_frame_uniform_values( *rebased );
    auto uniforms = iris_scene_uniforms( *frame, fp3d_camera::near_clip, fp3d_camera::far_clip );
    CHECK( uniforms.at( "previousCameraPositionInt" ) == rebased_values.at( "previousCameraPositionInt" ) );
    CHECK( uniforms.at( "previousCameraPositionFract" ) ==
           rebased_values.at( "previousCameraPositionFract" ) );
    CHECK( uniforms.at( "cameraPositionInt" ) == rebased_values.at( "cameraPositionInt" ) );
    CHECK( uniforms.at( "cameraPositionFract" ) == rebased_values.at( "cameraPositionFract" ) );
    auto daylight = *frame;
    daylight.sun_direction[1] *= -1.f;
    const auto daylight_values = iris_scene_uniforms( daylight, fp3d_camera::near_clip,
                                 fp3d_camera::far_clip );
    CHECK( daylight_values.at( "shadowLightPosition" ) == daylight_values.at( "sunPosition" ) );
    CHECK( uniforms.at( "shadowLightPosition" ) == uniforms.at( "moonPosition" ) );
    // This pixel fixture's geometry shaders map local coordinates directly
    // to clip space. Keep that origin fixed after testing the frame uniforms.
    uniforms["cata_iris_camera_offset"] = std::vector<float>{ 0.f, 0.f, 0.f };
    uniforms.merge( iris_shadow_uniforms( shadow_clip, { 0.f, 0.f, 0.f } ) );
    REQUIRE( post.record( command, target, slot, 0.f, std::move( uniforms ),
                          { atlas.get(), { target.color_format(), 1, 1 } }, bind, draw_glass,
                          draw_refracted_glass, bind_opaque, bind_shadow ) );
    REQUIRE( slot.images );
    CHECK( slot.images->specs.at( "colortex0:0" ).format == hdr );
    CHECK( slot.images->textures.images().at( "colortex0:0" ) != target.native_color() );
    CHECK( slot.images->specs.at( "shadowtex0:4" ).width == 32 );
    CHECK( slot.images->specs.at( "shadowcolor0:10" ).height == 32 );
    CHECK( slot.images->textures.images().at( "shadowtex0:4" ) !=
           slot.images->textures.images().at( "shadowtex1:5" ) );
    CHECK( slot.images->specs.at( "colortex1:1" ).format == SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT );
    CHECK( slot.images->specs.at( "colortex1:1" ).width == 32 );
    CHECK( slot.images->specs.at( "colortex5:1" ).format == SDL_GPU_TEXTUREFORMAT_R32_FLOAT );
    CHECK( slot.images->specs.at( "colortex7:1" ).format == SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT );
    CHECK( slot.images->specs.at( "colortex9:1" ).opaque_alpha );
    CHECK( slot.images->specs.at( "colortex10:1" ).opaque_alpha );
    CHECK( slot.images->specs.at( "colortex15:0" ).clear_color == std::array<float, 4>{ 1.25f, -2.f, .5f, .25f } );
    CHECK( slot.images->textures.images().at( "depthtex1:0" ) == target.depth() );
    CHECK( slot.images->textures.images().at( "depthtex0:7" ) !=
           slot.images->textures.images().at( "depthtex0:6" ) );
    const SDL_GPUTransferBufferCreateInfo info{ SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, 256, 0 };
    auto *readback = SDL_CreateGPUTransferBuffer( device.get(), &info );
    REQUIRE( readback );
    auto *copy = SDL_BeginGPUCopyPass( command );
    REQUIRE( copy );
    SDL_GPUTextureRegion source{};
    source.texture = target.native_color();
    source.w = 64;
    source.h = source.d = 1;
    const SDL_GPUTextureTransferInfo destination{ readback, 0, 64, 1 };
    SDL_DownloadFromGPUTexture( copy, &source, &destination );
    SDL_EndGPUCopyPass( copy );
    auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence( command );
    REQUIRE( fence );
    REQUIRE( SDL_WaitForGPUFences( device.get(), true, &fence, 1 ) );
    const auto *pixel = static_cast<const Uint8 *>( SDL_MapGPUTransferBuffer( device.get(), readback, false ) );
    REQUIRE( pixel );
    const auto region_color = []( int x ) {
        return x < 32 ? std::array{ 159, 235, 91 } :
               x < 56 ? std::array{ 64, 88, 24 } : std::array{ 191, 223, 111 };
    };
    for( int x = 0; x < 64; ++x ) {
        CAPTURE( x );
        const auto center = region_color( x );
        // The final composite samples a half-width intermediate. Each full-size
        // pixel is a quarter texel from the center of its source pixel.
        const auto neighbor = region_color( x + ( x % 2 == 0 ? -1 : 1 ) );
        for( size_t channel = 0; channel < center.size(); ++channel ) {
            const int expected = ( 3 * center[channel] + neighbor[channel] + 2 ) / 4;
            CHECK( std::abs( static_cast<int>( pixel[x * 4 + channel] ) - expected ) <= 4 );
        }
    }
    SDL_UnmapGPUTransferBuffer( device.get(), readback );
    SDL_ReleaseGPUTransferBuffer( device.get(), readback );
    SDL_ReleaseGPUFence( device.get(), fence );
    // With no viable water stage the native scene still draws the water and
    // the pack's composite/final programs transform that colour.
    world.batches.resize( 1 );
    world.opaque_batches = world.badge_end = world.blend_end = 1;
    world.width = 64;
    world.height = 1;
    for( size_t i = 0; i < 2; ++i ) {
        world.instances[i].offset[3] = 2.f;
        world.instances[i].tint = { .2f, .5f, .75f, 1.f };
    }
    REQUIRE( stage_instances( device.get(), world.instances, instances, false ) );
    REQUIRE( stage_draws( device.get(), world, native_pipelines.draw_commands ) );
    auto conditional_water = compiled;
    ++conditional_water.revision;
    conditional_water.properties.materials["block.properties"] = {
        { 10002, { "minecraft:water:depth=shallow" } }
    };
    REQUIRE( post.update( device.get(), conditional_water ) );
    CHECK( post.uses_water() );

    auto fallback = compiled;
    const auto keep = []( const auto &stage ) {
        return stage.program == "gbuffers_water" || stage.program == "composite2" ||
               stage.program == "composite10" || stage.program == "final";
    };
    fallback.stages.erase( std::remove_if( fallback.stages.begin(), fallback.stages.end(),
    [&]( const auto &stage ) { return !keep( stage ); } ), fallback.stages.end() );
    fallback.properties.materials.erase( "block.properties" );
    for( int variant = 0; variant < 4; ++variant ) {
        CAPTURE( variant );
        if( variant == 1 ) {
            fallback.stages.erase( std::remove_if( fallback.stages.begin(), fallback.stages.end(),
            []( const auto &stage ) { return stage.program == "gbuffers_water"; } ), fallback.stages.end() );
        }
        if( variant >= 2 ) {
            REQUIRE( choose( variant == 2 ? "broken-water" : "unsupported-water-resource" ) );
            const auto fallback_deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 20 );
            while( poll_iris_compilation().running && std::chrono::steady_clock::now() < fallback_deadline ) {
                SDL_Delay( 10 );
            }
            fallback = poll_iris_compilation();
            REQUIRE_FALSE( fallback.running );
            REQUIRE( fallback.diagnostics.empty() );
            if( variant == 2 ) {
                REQUIRE( fallback.water_diagnostics.size() == 1 );
                CHECK( fallback.water_diagnostics.front().find( "gbuffers_water.fsh" ) != std::string::npos );
                CHECK( fallback.water_diagnostics.front().find( "P7_WATER_COMPILE_FAILURE" ) != std::string::npos );
                CHECK( fallback.stages.size() == 6 );
                CHECK( status().find( "水面程序编译失败" ) != std::string::npos );
            } else {
                REQUIRE( fallback.water_diagnostics.empty() );
                REQUIRE( fallback.stages.size() == 8 );
            }
        }
        // The first two graphs are derived from the currently compiled fixture.
        // Give each a distinct revision solely for the GPU slot cache.
        fallback.revision = latest + 10 + variant;
        REQUIRE( post.update( device.get(), fallback ) );
        CHECK_FALSE( post.uses_water() );
        const std::array<std::string_view, 4> reasons{
            "pack does not map water or glass in block.properties",
            "pack does not provide gbuffers_water",
            "gbuffers_water compilation failed:",
            "gbuffers_water GPU setup failed: Missing Iris sampler resource: waterOnlyTexture"
        };
        CHECK( post.water_fallback_reason().compare( 0, reasons[variant].size(), reasons[variant] ) == 0 );
        command = SDL_AcquireGPUCommandBuffer( device.get() );
        REQUIRE( command );
        if( variant == 0 ) {
            auto *transfer = SDL_BeginGPUCopyPass( command );
            REQUIRE( transfer );
            REQUIRE( instances.record( transfer ) );
            REQUIRE( native_pipelines.draw_commands.record( transfer ) );
            SDL_EndGPUCopyPass( transfer );
        }
        REQUIRE( record_world( command, target, world, atlas.get(), native_pipelines.pipelines, meshes,
                               instances.get(), native_pipelines.draw_commands.get() ) );
        REQUIRE( post.record( command, target, slot, 0.f ) );
        CHECK( slot.images->specs.count( "depthtex0:1" ) == 0 );
        readback = SDL_CreateGPUTransferBuffer( device.get(), &info );
        REQUIRE( readback );
        copy = SDL_BeginGPUCopyPass( command );
        REQUIRE( copy );
        const SDL_GPUTextureTransferInfo fallback_destination{ readback, 0, 64, 1 };
        SDL_DownloadFromGPUTexture( copy, &source, &fallback_destination );
        SDL_EndGPUCopyPass( copy );
        fence = SDL_SubmitGPUCommandBufferAndAcquireFence( command );
        REQUIRE( fence );
        REQUIRE( SDL_WaitForGPUFences( device.get(), true, &fence, 1 ) );
        pixel = static_cast<const Uint8 *>( SDL_MapGPUTransferBuffer( device.get(), readback, false ) );
        REQUIRE( pixel );
        for( int x : { 16, 48 } ) {
            CHECK( std::abs( static_cast<int>( pixel[x * 4] ) - 64 ) <= 1 );
            CHECK( std::abs( static_cast<int>( pixel[x * 4 + 1] ) - 127 ) <= 1 );
            CHECK( std::abs( static_cast<int>( pixel[x * 4 + 2] ) - 204 ) <= 1 );
        }
        SDL_UnmapGPUTransferBuffer( device.get(), readback );
        SDL_ReleaseGPUTransferBuffer( device.get(), readback );
        SDL_ReleaseGPUFence( device.get(), fence );
    }
    // Make the unavailable resource a non-water requirement as well. The
    // successful water-only fallback must not hide a shared dependency error.
    const auto final_fragment = std::find_if( fallback.stages.begin(), fallback.stages.end(),
    []( const auto &stage ) { return stage.program == "final" && stage.stage == "frag"; } );
    REQUIRE( final_fragment != fallback.stages.end() );
    final_fragment->layout.samplers.push_back( { "waterOnlyTexture", "sampler2D" } );
    ++fallback.revision;
    REQUIRE_FALSE( post.update( device.get(), fallback ) );
    CHECK( std::string_view( SDL_GetError() ).find( "without gbuffers_water" ) != std::string_view::npos );
    CHECK( post.water_fallback_reason().empty() );

    REQUIRE( choose( "history-test" ) );
    const auto history_deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 20 );
    while( poll_iris_compilation().running && std::chrono::steady_clock::now() < history_deadline ) {
        SDL_Delay( 10 );
    }
    const auto &history_pack = poll_iris_compilation();
    REQUIRE_FALSE( history_pack.running );
    REQUIRE( history_pack.diagnostics.empty() );
    REQUIRE( history_pack.stages.size() == 4 );
    REQUIRE( post.update( device.get(), history_pack ) );
    if( history_pack.properties.documents.count( "item.properties" ) ) {
        CHECK( post.held_item_id( "flashlight_on" ) == 42 );
        CHECK( post.held_item_id( "flashlight" ) == -1 );
        CHECK( post.held_item_id( "" ) == -1 );
    }
    fp3d_iris::scene_post::frame_slot history_slot;
    const bool tests_wetness = std::any_of( history_pack.stages.begin(), history_pack.stages.end(),
    []( const auto &stage ) {
        return stage.layout.wetness_half_life == 2.f && stage.layout.dryness_half_life == 4.f;
    } );
    const bool tests_brightness = std::any_of( history_pack.stages.begin(), history_pack.stages.end(),
    []( const auto &stage ) {
        return stage.layout.uniforms.count( "screenBrightness" ) != 0;
    } );
    override_option brightness( "FP3D_IRIS_BRIGHTNESS", "0.5" );
    const auto read_history = [&]( fp3d_iris::scene_post::frame_slot &draw_slot,
                                   const fp3d_iris::scene_post::frame_slot *prior_slot,
                                   float time, int expected_transition, bool retain_render_history = true ) {
        auto *cmd = SDL_AcquireGPUCommandBuffer( device.get() );
        REQUIRE( cmd );
        fp3d_iris::uniform_values weather{
            { "rainStrength", std::vector<float>{ time == .2f ? 1.f : 0.f } }
        };
        REQUIRE( post.record( cmd, target, draw_slot, time, std::move( weather ),
                              {}, {}, {}, {}, {}, {}, prior_slot, retain_render_history ) );
        CHECK( draw_slot.images->textures.images().count( "colortex5:0" ) == 1 );
        CHECK( draw_slot.images->textures.images().count( "colortex5:alt" ) == 1 );
        auto *transfer = SDL_CreateGPUTransferBuffer( device.get(), &info );
        REQUIRE( transfer );
        auto *download = SDL_BeginGPUCopyPass( cmd );
        REQUIRE( download );
        const SDL_GPUTextureTransferInfo location{ transfer, 0, 64, 1 };
        SDL_DownloadFromGPUTexture( download, &source, &location );
        SDL_EndGPUCopyPass( download );
        auto *complete = SDL_SubmitGPUCommandBufferAndAcquireFence( cmd );
        REQUIRE( complete );
        REQUIRE( SDL_WaitForGPUFences( device.get(), true, &complete, 1 ) );
        const auto *mapped = static_cast<const Uint8 *>( SDL_MapGPUTransferBuffer( device.get(), transfer, false ) );
        REQUIRE( mapped );
        const int red = mapped[0];
        if( history_pack.properties.uniform_expressions.count( "historyFade" ) ) {
            CHECK( std::abs( static_cast<int>( mapped[1] ) - expected_transition ) <= 1 );
        }
        if( tests_wetness ) {
            CHECK( std::abs( static_cast<int>( mapped[2] ) - expected_transition ) <= 1 );
        }
        SDL_UnmapGPUTransferBuffer( device.get(), transfer );
        SDL_ReleaseGPUTransferBuffer( device.get(), transfer );
        SDL_ReleaseGPUFence( device.get(), complete );
        return red;
    };
    CHECK( read_history( slot, nullptr, 0.f, 0 ) == 64 );
    CHECK( std::abs( read_history( history_slot, &slot, .2f, 128 ) - 128 ) <= 1 );
    CHECK( read_history( slot, &history_slot, .6f, 64 ) == 191 );
    CHECK( read_history( history_slot, &slot, .6f, 64, false ) == 64 );
    CHECK( read_history( history_slot, nullptr, .6f, 0 ) == 64 );
    if( tests_brightness ) {
        override_option dim( "FP3D_IRIS_BRIGHTNESS", "0.25" );
        CHECK( read_history( slot, nullptr, .6f, 0 ) == 32 );
    }
    REQUIRE( choose( "off" ) );
    CHECK( poll_iris_compilation().stages.empty() );
    CHECK_FALSE( post.update( device.get(), poll_iris_compilation() ) );
}

TEST_CASE( "fp3d_selected_iris_pack_tracks_selection_and_refresh", "[.][iris_selection]" )
{
    using namespace fp3d_shaderpacks;
    const char *folder = std::getenv( "CATA_IRIS_TEST_PACK_ROOT" );
    REQUIRE( folder );
    REQUIRE( std::filesystem::u8path( directory() ) == std::filesystem::u8path( folder ) );
    const auto off = selected_iris_pack();
    CHECK_FALSE( off.source );
    REQUIRE( choose( "photon_v1.4.zip" ) );
    const auto photon = selected_iris_pack();
    REQUIRE( photon.source );
    INFO( photon.source->error );
    REQUIRE( photon.source->error.empty() );
    CHECK( photon.source->program_directory == "world0" );
    CHECK( std::find( photon.source->programs.begin(), photon.source->programs.end(),
                      "world0/gbuffers_water" ) != photon.source->programs.end() );
    const auto without_bloom = fp3d_iris::prepare_pack_compilation( *photon.source, { { "BLOOM", "0" } } );
    const auto with_bloom = fp3d_iris::prepare_pack_compilation( *photon.source, { { "BLOOM", "1" } } );
    INFO( without_bloom.error );
    REQUIRE( without_bloom.error.empty() );
    INFO( with_bloom.error );
    REQUIRE( with_bloom.error.empty() );
    const auto contains = []( const fp3d_iris::pack_compilation &plan, const std::string &name ) {
        return std::any_of( plan.programs.begin(), plan.programs.end(), [&]( const auto &job ) {
            return job.name == name;
        } );
    };
    CHECK_FALSE( contains( without_bloom, "composite11" ) );
    CHECK( contains( with_bloom, "composite11" ) );
    CHECK( contains( without_bloom, "gbuffers_water" ) );
    CHECK( selected_iris_pack().source == photon.source );
    request_reload();
    CHECK( selected_iris_pack().revision != photon.revision );
    CHECK( selected_iris_pack().source != photon.source );
    REQUIRE( choose( "dimension-test" ) );
    const auto custom = selected_iris_pack();
    REQUIRE( custom.source );
    REQUIRE( custom.source->error.empty() );
    CHECK( custom.source->program_directory == "main" );
    CHECK( custom.source->programs == std::vector<std::string>{ "main/final" } );
    REQUIRE( choose( "off" ) );
    CHECK_FALSE( selected_iris_pack().source );
    CHECK( photon.source->program_directory == "world0" );
}

TEST_CASE( "fp3d_iris_dispatches_photon_sky_compute", "[.][iris_compute_artifact]" )
{
    using namespace fp3d_iris;
    const char *file = std::getenv( "CATA_IRIS_TEST_COMPUTE_ARTIFACT" );
    REQUIRE( file );
    const auto artifact = load_compiled_shader( std::filesystem::u8path( file ) );
    INFO( artifact.error );
    REQUIRE( artifact.error.empty() );
    REQUIRE( artifact.layout.compute );
    CHECK( artifact.layout.compute->threads == std::array<unsigned, 3>{ 256, 1, 1 } );
    CHECK( artifact.layout.compute->groups == std::array<unsigned, 3>{ 1, 1, 1 } );
    REQUIRE( artifact.layout.compute->write_images.size() == 1 );
    CHECK( artifact.layout.compute->write_images.front().name == "colorimg4" );
    CHECK( artifact.layout.compute->write_images.front().format == "rgba16f" );
    REQUIRE( artifact.layout.samplers.size() == 1 );
    CHECK( artifact.layout.samplers.front().name == "colortex4" );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    struct video_scope {
        ~video_scope() {
            SDL_QuitSubSystem( SDL_INIT_VIDEO );
        }
    } video;
    std::unique_ptr<SDL_GPUDevice, decltype( &SDL_DestroyGPUDevice )> device(
        SDL_CreateGPUDevice( SDL_GPU_SHADERFORMAT_DXIL, true, "direct3d12" ), SDL_DestroyGPUDevice );
    INFO( SDL_GetError() );
    REQUIRE( device );
    const auto compute = create_compute_pipeline( device.get(), { artifact.layout, artifact.bytecode } );
    INFO( SDL_GetError() );
    REQUIRE( compute );

    const graph_image_spec spec{ SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, 256, 128 };
    const auto source = create_graph_texture( device.get(), spec,
                        SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET );
    const auto destination = create_graph_texture( device.get(), spec, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE );
    REQUIRE( source );
    REQUIRE( destination );
    SDL_GPUSamplerCreateInfo sampler_info{};
    const auto release_sampler = [&]( SDL_GPUSampler *sampler ) {
        SDL_ReleaseGPUSampler( device.get(), sampler );
    };
    std::unique_ptr<SDL_GPUSampler, decltype( release_sampler )> sampler(
        SDL_CreateGPUSampler( device.get(), &sampler_info ), release_sampler );
    REQUIRE( sampler );
    const uniform_values values{
        { "moonPhase", std::vector<std::int32_t>{ 0 } },
        { "sunAngle", std::vector<float>{ .25f } },
        { "rainStrength", std::vector<float>{ 0.f } },
        { "light_dir", std::vector<float>{ 0.f, 1.f, 0.f } },
        { "sun_dir", std::vector<float>{ 0.f, 1.f, 0.f } },
        { "time_sunrise", std::vector<float>{ 0.f } },
        { "time_sunset", std::vector<float>{ 0.f } },
        { "atmosphere_saturation_boost_amount", std::vector<float>{ 0.f } },
        { "moon_phase_brightness", std::vector<float>{ 1.f } }
    };
    const auto constants = pack_frame_uniforms( artifact.layout, values );
    REQUIRE( constants.error.empty() );
    REQUIRE( constants.missing.empty() );
    auto *command = SDL_AcquireGPUCommandBuffer( device.get() );
    REQUIRE( command );
    SDL_GPUColorTargetInfo color{};
    color.texture = source.get();
    color.clear_color = { .5f, .5f, .5f, 1.f };
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.store_op = SDL_GPU_STOREOP_STORE;
    auto *clear = SDL_BeginGPURenderPass( command, &color, 1, nullptr );
    REQUIRE( clear );
    SDL_EndGPURenderPass( clear );
    const graph_pass pass{ "deferred4_a", { "colortex4:0" }, { "colortex4:1" }, {}, pass_kind::compute,
        { { "colortex4:1", "colortex4:0" } }
    };
    const std::map<std::string, SDL_GPUTexture *> textures{
        { "colortex4:0", source.get() }, { "colortex4:1", destination.get() }
    };
    REQUIRE( record_gpu_graph( command, { "colortex4:0" }, { pass }, "colortex4:1", textures, {},
    { { pass.program, { compute.get(), { sampler.get() }, constants.bytes, artifact.layout.compute->groups } } },
    { { "colortex4:0", spec }, { "colortex4:1", spec } } ) );
    const auto release_transfer = [&]( SDL_GPUTransferBuffer *buffer ) {
        SDL_ReleaseGPUTransferBuffer( device.get(), buffer );
    };
    SDL_GPUTransferBufferCreateInfo readback_info{};
    readback_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    readback_info.size = spec.width * spec.height * 8;
    std::unique_ptr<SDL_GPUTransferBuffer, decltype( release_transfer )> readback(
        SDL_CreateGPUTransferBuffer( device.get(), &readback_info ), release_transfer );
    REQUIRE( readback );
    auto *copy = SDL_BeginGPUCopyPass( command );
    REQUIRE( copy );
    SDL_GPUTextureRegion region{};
    region.texture = destination.get();
    region.w = spec.width;
    region.h = spec.height;
    region.d = 1;
    const SDL_GPUTextureTransferInfo transfer{ readback.get(), 0, spec.width, spec.height };
    SDL_DownloadFromGPUTexture( copy, &region, &transfer );
    SDL_EndGPUCopyPass( copy );
    auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence( command );
    REQUIRE( fence );
    REQUIRE( SDL_WaitForGPUFences( device.get(), true, &fence, 1 ) );
    SDL_ReleaseGPUFence( device.get(), fence );
    const auto *pixels = static_cast<const Uint16 *>( SDL_MapGPUTransferBuffer( device.get(), readback.get(), false ) );
    REQUIRE( pixels );
    size_t written = 0;
    for( Uint32 y = 0; y < spec.height; ++y ) {
        for( Uint32 x = 0; x < spec.width; ++x ) {
            const Uint16 alpha = pixels[( y * spec.width + x ) * 4 + 3];
            written += alpha == 0;
            if( x == 191 && y >= 2 && y <= 11 ) {
                CHECK( alpha == 0 );
            }
        }
    }
    CHECK( written == 10 );
    CHECK( pixels[0] == 0x3800 );
    CHECK( pixels[3] == 0x3c00 );
    SDL_UnmapGPUTransferBuffer( device.get(), readback.get() );
}

TEST_CASE( "fp3d_iris_loads_verified_d3d12_artifacts", "[.][iris_artifact_gpu]" )
{
    const char *folder = std::getenv( "CATA_IRIS_TEST_ARTIFACTS" );
    REQUIRE( folder );
    const auto path = std::filesystem::u8path( folder );
    const auto vertex = path / "vert.dxil";
    const auto fragment = path / "frag.dxil";
    const auto modified = path / "modified.dxil";
    const auto damaged = fp3d_iris::load_compiled_shader( modified );
    CHECK( damaged.error.find( "SHA-256 mismatch" ) != std::string::npos );
    CHECK( damaged.bytecode.empty() );
    const auto missing = fp3d_iris::load_compiled_shader( path / "absent.dxil" );
    CHECK( missing.error.find( "absent.dxil.json" ) != std::string::npos );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    struct video_scope {
        ~video_scope() {
            SDL_QuitSubSystem( SDL_INIT_VIDEO );
        }
    } video;
    const auto destroy = []( SDL_GPUDevice *device ) { SDL_DestroyGPUDevice( device ); };
    std::unique_ptr<SDL_GPUDevice, decltype( destroy )> device(
        SDL_CreateGPUDevice( SDL_GPU_SHADERFORMAT_DXIL, true, "direct3d12" ), destroy );
    INFO( SDL_GetError() );
    REQUIRE( device );
    constexpr auto color = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    auto loaded = fp3d_iris::load_graphics_program( device.get(), { vertex, {} }, { fragment, {} }, {},
                  { { color, {} } } );
    INFO( SDL_GetError() );
    REQUIRE( loaded.program );
    CHECK( loaded.program->stage().pipeline );
    CHECK( loaded.vertex.input_locations.empty() );
    CHECK( loaded.fragment.output_locations == std::vector<unsigned>{ 0 } );
    REQUIRE( loaded.fragment.samplers.size() == 1 );
    CHECK( loaded.fragment.samplers.front().name == "colortex0" );
    REQUIRE( !loaded.fragment.cache_key.empty() );
    CHECK( fp3d_iris::load_compiled_shader( fragment, loaded.fragment.cache_key ).error.empty() );
    CHECK( fp3d_iris::load_compiled_shader( fragment, loaded.vertex.cache_key ).error.find(
               "cache key mismatch" ) != std::string::npos );
    CHECK_FALSE( fp3d_iris::load_graphics_program( device.get(), { fragment, {} }, { vertex, {} }, {},
                 { { color, {} } } ).program );

    using namespace fp3d_iris;
    const auto water_vertex_path = path / "water" / "vert.dxil";
    const auto water_fragment_path = path / "water" / "frag.dxil";
    const auto water_vertex = load_compiled_shader( water_vertex_path );
    const auto water_fragment = load_compiled_shader( water_fragment_path );
    REQUIRE( water_vertex.error.empty() );
    REQUIRE( water_fragment.error.empty() );
    graphics_pass_artifacts water{
        { water_vertex_path, water_vertex.layout.cache_key },
        { water_fragment_path, water_fragment.layout.cache_key },
        fp3d_gpu::native_mesh_vertex_input(), {}
    };
    for( const auto *layout : { &water_vertex.layout, &water_fragment.layout } ) {
        for( const auto &sampler : layout->samplers ) {
            water.sampler_images.emplace( sampler.name, "fixture" );
        }
    }
    pack_fullscreen_program water_pass{ "gbuffers_water", {}, {}, color_buffer_bank::scene,
                                        pass_kind::geometry, "depthtex0" };
    REQUIRE( bind_compiled_program( water_pass, water_vertex.layout, water_fragment.layout,
                                    water.sampler_images ).empty() );
    auto mismatched = water_fragment.layout;
    mismatched.target_directive = "/* RENDERTARGETS: 3 */";
    CHECK( bind_compiled_program( water_pass, water_vertex.layout, mismatched, water.sampler_images ).find(
               "disagree" ) != std::string::npos );
    pack_fullscreen_program final_pass{ "final", {}, {} };
    REQUIRE( bind_compiled_program( final_pass, loaded.vertex, loaded.fragment,
    { { "colortex0", "colortex13" } } ).empty() );
    const auto plan = build_pack_fullscreen_graph( { "fixture" }, { water_pass, final_pass }, "display" );
    REQUIRE( plan.error.empty() );
    CHECK( plan.passes.front().writes == std::vector<std::string>{ "colortex3:1", "colortex13:1" } );
    std::map<std::string, graphics_pass_artifacts> artifacts{
        { "gbuffers_water", water },
        { "final", { { vertex, loaded.vertex.cache_key }, { fragment, loaded.fragment.cache_key }, {},
            { { "colortex0", "colortex13" } } } }
    };
    const std::map<std::string, graph_image_spec> specs{
        { "colortex3:1", { color, 64, 64 } }, { "colortex13:1", { color, 64, 64 } },
        { "display:1", { color, 64, 64 } },
        { "depthtex0:1", { SDL_GPU_TEXTUREFORMAT_D32_FLOAT, 64, 64 } }
    };
    graphics_program_set active;
    REQUIRE( load_graphics_programs( device.get(), plan, artifacts, specs, active ) );
    REQUIRE( active.size() == 2 );
    const auto *final_pipeline = active.at( "final" ).program->stage().pipeline;
    REQUIRE( final_pipeline );
    artifacts.at( "final" ).fragment.cache_key = loaded.vertex.cache_key;
    CHECK_FALSE( load_graphics_programs( device.get(), plan, artifacts, specs, active ) );
    CHECK( std::string( SDL_GetError() ).find( "Iris pass final: Iris cache key mismatch" ) != std::string::npos );
    CHECK( active.at( "final" ).program->stage().pipeline == final_pipeline );
    artifacts.at( "final" ).fragment.cache_key = loaded.fragment.cache_key;
    artifacts.at( "final" ).sampler_images.at( "colortex0" ) = "fixture";
    CHECK_FALSE( load_graphics_programs( device.get(), plan, artifacts, specs, active ) );
    CHECK( std::string( SDL_GetError() ).find( "sampler bindings changed for final" ) != std::string::npos );
    CHECK( active.at( "final" ).program->stage().pipeline == final_pipeline );
}
#endif

TEST_CASE( "fp3d_iris_water_camera_matches_native_clip", "[fp3d][iris_water]" )
{
    fp3d_gpu_camera_math::camera camera;
    camera.yaw_degrees = 27.f;
    camera.pitch_degrees = -19.f;
    camera.eye_east = 12.f;
    camera.eye_height = 3.f;
    camera.eye_south = -7.f;
    camera.aspect = 1.6f;
    const auto native = fp3d_gpu_camera_math::clip_from_world( camera );
    REQUIRE( native );
    const auto values = fp3d_gpu_world_qa::iris_camera_uniforms( *native, camera.near_clip, camera.far_clip );
    const auto multiply = []( const fp3d_iris::uniform_values &inputs, const char *name,
    const std::array<float, 4> &v ) {
        const auto &m = std::get<std::vector<float>>( inputs.at( name ) );
        std::array<float, 4> result{};
        for( int row = 0; row < 4; ++row ) {
            for( int col = 0; col < 4; ++col ) {
                result[row] += m[col * 4 + row] * v[col];
            }
        }
        return result;
    };
    const std::array<float, 4> world{ 15.f, 0.f, -14.f, 1.f };
    const auto &camera_offset = std::get<std::vector<float>>( values.at( "cata_iris_camera_offset" ) );
    const std::array<float, 4> relative{ world[0] - camera_offset[0], world[1] - camera_offset[1],
                                       world[2] - camera_offset[2], 1.f };
    const auto view = multiply( values, "gbufferModelView", relative );
    const auto clip = multiply( values, "gbufferProjection", view );
    const auto projected = native->transform( world[0], world[1], world[2] );
    CHECK( clip[0] == Approx( projected[0] ).margin( .00001f ) );
    CHECK( clip[1] == Approx( -projected[1] ).margin( .00001f ) );
    CHECK( ( clip[2] + clip[3] ) * .5f == Approx( projected[2] ).margin( .00001f ) );
    CHECK( clip[3] == Approx( projected[3] ).margin( .00001f ) );
    const auto eye = multiply( values, "gbufferProjectionInverse", clip );
    const auto back = multiply( values, "gbufferModelViewInverse", eye );
    for( int i = 0; i < 4; ++i ) {
        CHECK( eye[i] == Approx( view[i] ).margin( .00001f ) );
        CHECK( back[i] == Approx( relative[i] ).margin( .00001f ) );
    }
    auto previous = camera;
    previous.yaw_degrees -= 41.f;
    previous.pitch_degrees += 14.f;
    previous.eye_east -= .75f;
    previous.eye_height += .2f;
    previous.eye_south += .4f;
    const auto native_previous = fp3d_gpu_camera_math::clip_from_world( previous );
    REQUIRE( native_previous );
    const auto prior = fp3d_gpu_world_qa::iris_camera_uniforms( *native_previous, camera.near_clip,
                       camera.far_clip );
    const std::array<float, 4> moved{ back[0] + camera.eye_east - previous.eye_east,
                                    back[1] + camera.eye_height - previous.eye_height,
                                    back[2] + camera.eye_south - previous.eye_south, 1.f };
    const auto prior_view = multiply( prior, "gbufferModelView", moved );
    const auto prior_clip = multiply( prior, "gbufferProjection", prior_view );
    const auto prior_expected = native_previous->transform( world[0], world[1], world[2] );
    CHECK( prior_clip[0] / prior_clip[3] == Approx( prior_expected[0] / prior_expected[3] ).margin( .00001f ) );
    CHECK( prior_clip[1] / prior_clip[3] == Approx( -prior_expected[1] / prior_expected[3] ).margin( .00001f ) );
}

TEST_CASE( "fp3d_iris_layout_binds_named_resources_and_std140_uniforms", "[fp3d][iris_water]" )
{
    using namespace fp3d_iris;
    const std::string source = R"({
        "version":1, "stage":"frag", "format":"dxil",
        "bytecode_sha256":"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
        "samplers":[{"name":"depthtex1","type":"sampler2D","slot":0},
                    {"name":"shadowtex1","type":"sampler2DShadow","slot":1}],
        "frame":{"size":80,"members":[{"name":"matrix","type":"mat3","offset":0,"matrix_stride":16},
                                     {"name":"isEyeInWater","type":"int","offset":48},
                                     {"name":"view_res","type":"vec2","offset":56},
                                     {"name":"spare","type":"uint","offset":64}]}
    })";
    const auto layout = parse_shader_layout( source );
    INFO( layout.error );
    REQUIRE( layout.error.empty() );
    REQUIRE( layout.samplers.size() == 2 );
    CHECK( layout.samplers[1].type == "sampler2DShadow" );
    const auto inputs = resolve_sampler_inputs( layout,
    { { "shadowtex1", "shadowtex1:1" }, { "depthtex1", "depthtex1:0" } } );
    CHECK( inputs.error.empty() );
    CHECK( inputs.images == std::vector<std::string>{ "depthtex1:0", "shadowtex1:1" } );
    CHECK( !resolve_sampler_inputs( layout, { { "depthtex1", "depthtex1:0" } } ).error.empty() );
    shader_layout vertex;
    vertex.stage = "vert";
    vertex.format = "dxil";
    vertex.samplers = { { "noise", "sampler2D" } };
    pack_fullscreen_program water{ "water", "/* RENDERTARGETS: 3 */", {},
                                  color_buffer_bank::scene, pass_kind::geometry };
    REQUIRE( bind_program_sampler_inputs( water, vertex, layout,
    { { "noise", "noise" }, { "shadowtex1", "shadowtex1" }, { "depthtex1", "depthtex1" } } ).empty() );
    const auto graph = build_pack_fullscreen_graph( { "noise", "depthtex1", "shadowtex1" },
                       { water }, "colortex3" );
    REQUIRE( graph.error.empty() );
    CHECK( graph.passes[0].vertex_reads == std::vector<std::string>{ "noise:0" } );
    CHECK( graph.passes[0].reads == std::vector<std::string>{ "depthtex1:0", "shadowtex1:0" } );
    CHECK_FALSE( bind_program_sampler_inputs( water, vertex, layout, { { "noise", "other" } } ).empty() );
    CHECK( water.vertex_samplers == std::vector<std::string>{ "noise" } );
    frame_inputs frame{};
    frame.current.width = 800;
    frame.current.height = 600;
    frame.current.eye_in_water = 1;
    auto values = native_frame_uniform_values( frame );
    values.emplace( "matrix", std::vector<float>{ 1, 2, 3, 4, 5, 6, 7, 8, 9 } );
    const auto packed = pack_frame_uniforms( layout, values );
    REQUIRE( packed.error.empty() );
    REQUIRE( packed.bytes.size() == 80 );
    std::array<float, 12> matrix;
    std::memcpy( matrix.data(), packed.bytes.data(), sizeof( matrix ) );
    CHECK( matrix == std::array<float, 12>{ 1, 2, 3, 0, 4, 5, 6, 0, 7, 8, 9, 0 } );
    std::int32_t eye = 0;
    std::memcpy( &eye, packed.bytes.data() + 48, sizeof( eye ) );
    CHECK( eye == 1 );
    std::array<float, 2> resolution;
    std::memcpy( resolution.data(), packed.bytes.data() + 56, sizeof( resolution ) );
    CHECK( resolution == std::array<float, 2>{ 800, 600 } );
    CHECK( packed.missing == std::vector<std::string>{ "spare" } );
    CHECK( !pack_frame_uniforms( layout, { { "isEyeInWater", std::vector<float>{ 1 } } } ).error.empty() );
    auto overlapping = source;
    overlapping.replace( overlapping.find( "\"offset\":56" ), 11, "\"offset\":48" );
    CHECK( parse_shader_layout( overlapping ).error.find( "Overlapping" ) != std::string::npos );
}

TEST_CASE( "fp3d_iris_shadow_replay_layout_requires_indexed_draw_inputs", "[fp3d][iris_water]" )
{
    using namespace fp3d_iris;
    const std::string source = R"({
        "version":1, "stage":"comp", "format":"dxil",
        "bytecode_sha256":"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
        "samplers":[], "threads":[64,1,1],
        "shadow_replay_buffers":[9,10,11],
        "write_images":[{"name":"volume","format":"r8ui","dimensions":3,"read_write":false}],
        "frame":{"size":16,"members":[{"name":"cata_iris_replay_draw","type":"uvec4","offset":0}]}
    })";
    const auto layout = parse_shader_layout( source );
    INFO( layout.error );
    REQUIRE( layout.error.empty() );
    REQUIRE( layout.compute );
    CHECK( layout.compute->shadow_replay_buffers == std::vector<unsigned>{ 9, 10, 11 } );
    const auto uniforms = pack_frame_uniforms( layout, {
        { "cata_iris_replay_draw", std::vector<std::uint32_t>{ 4, 6, 18, 2 } }
    } );
    REQUIRE( uniforms.error.empty() );
    REQUIRE( uniforms.bytes.size() == 16 );
    std::array<std::uint32_t, 4> draw;
    std::memcpy( draw.data(), uniforms.bytes.data(), 16 );
    CHECK( draw == std::array<std::uint32_t, 4>{ 4, 6, 18, 2 } );
    auto malformed = source;
    malformed.replace( malformed.find( "[9,10,11]" ), 9, "[9,9,12]" );
    CHECK( parse_shader_layout( malformed ).error.find( "geometry binding" ) != std::string::npos );
    malformed = source;
    malformed.replace( malformed.find( "uvec4" ), 5, "ivec4" );
    CHECK( parse_shader_layout( malformed ).error.find( "draw constants" ) != std::string::npos );
}

TEST_CASE( "fp3d_input_frame_advances_only_with_sdl_presentation",
           "[fp3d][gpu_presentation]" )
{
    fp3d_gpu::frame_presentation<unsigned> view;
    CHECK_FALSE( view.target_view() );
    view.submit( 1 );
    CHECK_FALSE( view.target_view() );
    view.begin_composition();
    view.world_composed();
    CHECK( view.target_view() == 1 );
    view.finish_present( true );
    view.submit( 2 );
    CHECK( view.target_view() == 1 );
    CHECK( view.submitted_view() == 2 );

    view.begin_composition();
    view.world_composed();
    CHECK( view.target_view() == 2 );
    view.finish_present( false );
    CHECK( view.target_view() == 1 );

    // A skipped native submit leaves the same texture and metadata available.
    view.begin_composition();
    view.world_composed();
    view.finish_present( true );
    CHECK( view.target_view() == 2 );

    view.begin_composition();
    CHECK_FALSE( view.target_view() );
    view.finish_present( true );
    CHECK_FALSE( view.target_view() );

    view.clear();
    view.begin_composition();
    view.world_composed();
    CHECK_FALSE( view.target_view() );
    view.finish_present( true );
    CHECK_FALSE( view.target_view() );
}

TEST_CASE( "fp3d_world_prepares_at_most_once_while_a_submission_is_busy",
           "[fp3d][gpu_presentation]" )
{
    using fp3d_gpu::preparation_mode;
    fp3d_gpu::frame_preparation preparation;
    CHECK( preparation.choose( false, false ) == preparation_mode::defer );
    CHECK( preparation.choose( true, false ) == preparation_mode::refresh_materials );
    preparation.submitted();
    CHECK( preparation.choose( false, true ) == preparation_mode::reuse_materials );
    CHECK( preparation.choose( false, true ) == preparation_mode::defer );
    CHECK( preparation.choose( false, false ) == preparation_mode::defer );
    CHECK( preparation.choose( true, true ) == preparation_mode::refresh_materials );
    CHECK( preparation.choose( false, true ) == preparation_mode::defer );
    preparation.submitted();
    CHECK( preparation.choose( false, true ) == preparation_mode::reuse_materials );
}

#ifdef _WIN32
TEST_CASE( "fp3d_iris_water_bed_atlas_wraps_across_tile_edges", "[fp3d][iris_water]" )
{
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( [] { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    std::unique_ptr<SDL_GPUDevice, decltype( &SDL_DestroyGPUDevice )> device(
        SDL_CreateGPUDevice( SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_DXBC, true,
                             "direct3d12" ), SDL_DestroyGPUDevice );
    REQUIRE( device );
    SDL_Renderer_Ptr renderer( SDL_CreateGPURenderer( device.get(), nullptr ) );
    REQUIRE( renderer );
    fp3d_materials::set_tileset( std::make_shared<tileset>(), renderer );
    on_out_of_scope cleanup( [] { fp3d_materials::release(); } );
    const fp3d_snapshot::scene_snapshot scene;
    fp3d_materials::prepare( scene );
    CHECK_FALSE( fp3d_materials::lookup_gpu( fp3d_materials::iris_water_bed_texture ) );
    fp3d_materials::prepare( scene, nullptr, nullptr, false, false, true );
    const auto uv = fp3d_materials::lookup_gpu( fp3d_materials::iris_water_bed_texture );
    REQUIRE( uv );
    CHECK( fp3d_materials::gpu_rect_is_opaque( *uv ) );
    auto *atlas = fp3d_materials::gpu_colour_atlas( renderer.get() );
    REQUIRE( atlas );
    constexpr int edge = 64;
    const int period = std::lround( ( uv->right - uv->left ) * atlas->w );
    REQUIRE( ( period > 0 && period < edge ) );
    CHECK( ( uv->bottom - uv->top ) * atlas->h == Approx( period ) );
    const SDL_Rect slot{ static_cast<int>( uv->left * atlas->w ) / edge * edge,
                         static_cast<int>( uv->top * atlas->h ) / edge * edge, edge, edge };
    REQUIRE( SDL_SetRenderTarget( renderer.get(), atlas ) );
    std::array<std::array<Uint8, 4>, edge * edge> pixels{};
    REQUIRE( ReadRenderPixels( renderer.get(), &slot, SDL_PIXELFORMAT_RGBA32,
                               pixels.data(), edge * 4 ) == 0 );
    CHECK( std::any_of( pixels.begin(), pixels.end(), [&]( const auto &p ) {
        return p != pixels.front();
    } ) );
    for( int y = 0; y < edge; ++y ) {
        for( int x = 0; x + period < edge; ++x ) {
            CHECK( pixels[y * edge + x] == pixels[y * edge + x + period] );
            CHECK( pixels[x * edge + y] == pixels[( x + period ) * edge + y] );
        }
    }
}
#endif

TEST_CASE( "fp3d_iris_collects_prepared_water_without_wet_pavement", "[fp3d][iris_water]" )
{
    using namespace fp3d_gpu_world_qa;
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 64, 64, 0 );
    scene.weather.particles = fp3d_weather::precipitation::rain;
    scene.weather.intensity = 1.f;
    for( const char *terrain : { "modded_current", "t_water_dp", "t_pavement" } ) {
        const int x = static_cast<int>( scene.cells.size() ) - 1;
        auto &tile = scene.cells.emplace_back();
        tile.position = scene.origin + tripoint_rel_ms( x, -3, 0 );
        tile.terrain = terrain;
    }
    fp3d_camera::pose pose;
    pose.eye.height = 1.5f;
    scene.cells[0].water = fp3d_snapshot::water_traits{ fp3d_snapshot::water_depth::shallow, true, true };
    fp3d_snapshot::connect_ground_terrain( scene );
    CHECK( scene.cells[0].ground_connections == 2 );
    CHECK( scene.cells[1].ground_connections == 4 );
    terrain_index index;
    const fp3d_iris::material_id_map water_materials( {
        { 10001, { "minecraft:water" } },
        { 10002, { "cdda:modded_current:flowing=true:salt=true" } },
        { 10003, { "cdda:t_water_dp:depth=deep" } }
    } );
    const auto world = prepare( scene, pose, false, 512, 512, true, false, false, false, nullptr,
                               nullptr, &index, false, nullptr, nullptr, 1.f, nullptr, nullptr, nullptr,
                               &water_materials );
    REQUIRE( world );
    REQUIRE( std::any_of( world->reflective_batches.begin(), world->reflective_batches.end(),
    []( const reflective_batch &entry ) { return entry.surface == reflective_surface::asphalt; } ) );
    const fp3d_gpu::indexed_mesh dynamic;
    const fp3d_gpu::indexed_mesh resident;
    const world_meshes meshes{ dynamic, &resident, { 4, 2, -3 } };
    const auto selected = collect_water_geometry( *world, meshes );
    REQUIRE( selected.size() == 2 );
    for( const auto surface : { reflective_surface::water_shallow, reflective_surface::water_deep } ) {
        const auto source = std::find_if( world->reflective_batches.begin(), world->reflective_batches.end(),
        [surface]( const reflective_batch &entry ) { return entry.surface == surface; } );
        const auto draw = std::find_if( selected.begin(), selected.end(),
        [surface]( const water_geometry_draw &entry ) { return entry.surface == surface; } );
        REQUIRE( source != world->reflective_batches.end() );
        REQUIRE( draw != selected.end() );
        CHECK( draw->iris_water_material == ( surface == reflective_surface::water_shallow ? 10002 : 10003 ) );
        CHECK( draw->draw.first_index == source->draws.first_index );
        CHECK( draw->draw.index_count == source->draws.index_count );
        CHECK( draw->draw.first_instance == source->draws.first_instance );
        CHECK( draw->draw.instance_count == source->draws.instance_count );
        CHECK( draw->draw.mesh == ( source->draws.resident ? &resident : &dynamic ) );
    }
    prepared_world resident_water;
    resident_water.reflective_batches.push_back( { { 7, 6, 21, 2, true, true }, {},
                                                 reflective_surface::water_deep } );
    const auto anchored = collect_water_geometry( resident_water, meshes );
    REQUIRE( anchored.size() == 1 );
    CHECK( anchored[0].draw.mesh == &resident );
    CHECK( anchored[0].draw.first_instance == 21 );
    CHECK( anchored[0].anchor_to_scene == meshes.resident_to_scene );

    resident_water.reflective_batches.push_back( { { 0, 6, 0, 1 }, {},
                                                 reflective_surface::water_shallow } );
    fp3d_iris::shader_layout vertex;
    vertex.stage = "vert";
    vertex.frame_size = 32;
    using scalar = fp3d_iris::uniform_scalar;
    vertex.uniforms = {
        { "cata_iris_anchor", { scalar::floating, 0, 3, 1, 0 } },
        { "cata_iris_lightmap", { scalar::floating, 16, 2, 1, 0 } },
        { "cata_iris_material", { scalar::floating, 24, 1, 1, 0 } }
    };
    fp3d_iris::graphics_stage stage;
    REQUIRE_FALSE( bind_iris_water_draws( resident_water, meshes, vertex,
                   fp3d_iris::material_id_map( {} ), {}, {}, stage ).error.empty() );
    CHECK( stage.draws.empty() );
    const fp3d_iris::material_id_map materials( { { 10001, { "water" } } } );
    const auto bound = bind_iris_water_draws( resident_water, meshes, vertex, materials, {},
                       { 16.f, 240.f }, stage );
    REQUIRE( bound.error.empty() );
    REQUIRE( stage.draw_vertex_constants.size() == 2 );
    std::array<float, 8> resident_constants;
    std::array<float, 8> dynamic_constants;
    std::memcpy( resident_constants.data(), stage.draw_vertex_constants[0].data(), 32 );
    std::memcpy( dynamic_constants.data(), stage.draw_vertex_constants[1].data(), 32 );
    CHECK( resident_constants == std::array<float, 8>{ 4, 2, -3, 0, 16, 240, 10001, 0 } );
    CHECK( dynamic_constants == std::array<float, 8>{ 0, 0, 0, 0, 16, 240, 10001, 0 } );

    prepared_world glazing;
    glazing.has_iris_glass = true;
    glazing.batches.push_back( { 0, 6, 0, 1 } );
    glazing.batches.back().iris_glass_material = 10080;
    glazing.batches.back().iris_glass_light = 0xf3;
    glazing.blend_end = 1;
    const fp3d_iris::material_id_map glass_only( { { 10080, { "glass" } } } );
    const auto glass = bind_iris_water_draws( glazing, meshes, vertex, glass_only, {}, {}, stage, true );
    REQUIRE( glass.error.empty() );
    CHECK( glass.water_instances == 0 );
    REQUIRE( stage.draws.size() == 1 );
    REQUIRE( stage.draw_vertex_constants.size() == 1 );
    std::array<float, 8> glass_constants;
    std::memcpy( glass_constants.data(), stage.draw_vertex_constants[0].data(), 32 );
    CHECK( glass_constants == std::array<float, 8>{ 0, 0, 0, 0, 48, 240, 10080, 0 } );

    const fp3d_iris::material_id_map shallow_only( {
        { 10002, { "minecraft:water:depth=shallow" } }
    } );
    const fp3d_iris::material_id_map terrain_materials( {
        { 10002, { "cdda:modded_current:flowing=true:salt=true" } },
        { 10004, { "minecraft:dirt" } }
    } );
    const auto mixed = prepare( scene, pose, false, 512, 512, true, false, false, false, nullptr,
                                nullptr, &index, false, nullptr, nullptr, 1.f, &terrain_materials, nullptr, nullptr,
                                &shallow_only );
    REQUIRE( mixed );
    CHECK( mixed->has_iris_shore_geometry );
    const auto bed = std::find_if( mixed->batches.begin(), mixed->batches.end(), []( const batch &entry ) {
        return entry.shore == model_key::shore_geometry::iris_bed;
    } );
    REQUIRE( bed != mixed->batches.end() );
    REQUIRE( bed->instance_count == 1 );
    CHECK( bed->iris_terrain_material == 10004 );
    const auto &bed_instances = bed->resident ? mixed->resident_instances : mixed->instances;
    REQUIRE_FALSE( bed->paged_instances );
    const auto first_bed = bed->first_instance -
                           ( bed->resident && mixed->resident_pages ? mixed->resident_pages->size() : 0 );
    REQUIRE( first_bed < bed_instances.size() );
    CHECK( bed_instances[first_bed].offset[1] == Approx( fp3d_scene::water_surface_height - .35f ) );
    CHECK( std::count_if( mixed->batches.begin(), mixed->batches.end(),
    []( const batch &entry ) { return entry.iris_water; } ) == 1 );
    const auto conditional = bind_iris_water_draws( *mixed, meshes, vertex, shallow_only, {},
                             { 16.f, 240.f }, stage );
    REQUIRE( conditional.error.empty() );
    REQUIRE( stage.draw_vertex_constants.size() == 1 );
    std::memcpy( dynamic_constants.data(), stage.draw_vertex_constants[0].data(), 32 );
    CHECK( dynamic_constants[6] == 10002.f );

    constexpr std::array<int, 2> water_columns{ -1, 0 };
    for( const int x : water_columns ) {
        auto &wall = scene.cells.emplace_back();
        wall.position = scene.origin + tripoint_rel_ms( x, -3, -1 );
        wall.kind = fp3d_snapshot::terrain_kind::wall;
        wall.terrain = "t_rock";
    }
    const auto submerged_walls = prepare( scene, pose, false, 512, 512, true, false, false, false,
                                          nullptr, nullptr, &index, false, nullptr, nullptr, 1.f,
                                          nullptr, nullptr, nullptr, &water_materials );
    REQUIRE( submerged_walls );
    using shore = model_key::shore_geometry;
    std::map<std::pair<int, shore>, float> tops;
    for( const auto &wall : submerged_walls->batches ) {
        if( wall.shore != shore::native_wall && wall.shore != shore::iris_wall ) {
            continue;
        }
        REQUIRE_FALSE( wall.resident );
        float top = 0.f;
        for( Uint32 i = wall.first_index; i < wall.first_index + wall.index_count; ++i ) {
            const auto &vertex = submerged_walls->geometry.vertices[submerged_walls->geometry.indices[i]];
            top = std::max( top, vertex.position[1] );
        }
        for( Uint32 i = wall.first_instance; i < wall.first_instance + wall.instance_count; ++i ) {
            const auto &offset = submerged_walls->instances[i].offset;
            tops[{ static_cast<int>( offset[0] ), wall.shore }] = top + offset[1];
        }
    }
    REQUIRE( tops.size() == 4 );
    for( const int x : water_columns ) {
        CHECK( tops.at( { x, shore::native_wall } ) == Approx( fp3d_scene::water_surface_height ) );
    }
    CHECK( tops.at( { -1, shore::iris_wall } ) == Approx( fp3d_scene::water_surface_height - shallow_water_depth ) );
    CHECK( tops.at( { 0, shore::iris_wall } ) == Approx( fp3d_scene::water_surface_height - deep_water_depth ) );
    CHECK( shore_geometry_visible( shore::native_wall, false ) );
    CHECK_FALSE( shore_geometry_visible( shore::native_wall, true ) );
    CHECK( shore_geometry_visible( shore::iris_wall, true ) );
    CHECK_FALSE( shore_geometry_visible( shore::iris_wall, false ) );
}

TEST_CASE( "fp3d_pickup_highlight_is_scoped_to_the_selected_container",
           "[fp3d][gpu_presentation]" )
{
    using highlight = fp3d_compositor::pickup_highlight;
    using namespace fp3d_gpu_world_qa;
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 64, 64, 0 );
    const tripoint_rel_ms offset( 0, -3, 0 );
    for( int x = 0; x < 2; ++x ) {
        auto &cell = scene.cells.emplace_back();
        cell.position = scene.origin + offset + tripoint_rel_ms( x, 0, 0 );
        cell.furniture = fp3d_furniture::describe( "f_locker" );
        REQUIRE( cell.furniture );
    }
    const highlight selected{ highlight::kind::furniture, scene.origin + offset, "f_locker", {} };
    fp3d_camera::pose view;
    view.eye.height = 1.5f;
    const auto render = [&]( const highlight *source ) {
        return prepare( scene, view, false, 512, 512, false, false, false, false,
                        nullptr, nullptr, nullptr, false, source );
    };
    const auto normal = render( nullptr );
    const auto picking = render( &selected );
    REQUIRE( normal );
    REQUIRE( picking );
    const auto amber_models = []( const prepared_world &world ) {
        return std::count_if( world.instances.begin(), world.instances.end(), []( const auto &instance ) {
            return instance.offset[3] == fp3d_gpu::pickup_model_material;
        } );
    };
    const auto amber_outlines = []( const prepared_world &world ) {
        return std::count_if( world.instances.begin(), world.instances.end(), []( const auto &instance ) {
            return instance.offset[3] == 2.f && instance.tint == pickup_edge_color;
        } );
    };
    CHECK( amber_models( *normal ) == 0 );
    CHECK( amber_models( *picking ) == 1 );
    CHECK( amber_outlines( *normal ) == 0 );
    CHECK( amber_outlines( *picking ) == 1 );
    CHECK( std::any_of( picking->instances.begin(), picking->instances.end(), []( const auto &instance ) {
        return instance.offset[3] == fp3d_gpu::pickup_model_material && instance.offset[0] == 0.f &&
               instance.offset[2] == -3.f;
    } ) );
}

TEST_CASE( "fp3d_models_the_cut_stump_at_ground_level",
           "[fp3d][gpu_presentation]" )
{
    using namespace fp3d_gpu_world_qa;
    const auto *model = fp3d_furniture::world_prop( "t_stump" );
    REQUIRE( model );
    CHECK( std::string_view( model->art ) == "t_stump" );
    CHECK_FALSE( fp3d_furniture::world_prop( "t_tree" ) );
    CHECK_FALSE( fp3d_furniture::world_prop( "t_tree_young" ) );
    CHECK_FALSE( fp3d_furniture::world_prop( "t_trunk" ) );
    model_key stump{ shape::built_terrain };
    stump.terrain_id = "t_stump";
    fp3d_geometry::mesh mesh;
    emit_model( stump, mesh );
    REQUIRE_FALSE( mesh.indices.empty() );
    const auto highest = std::max_element( mesh.vertices.begin(), mesh.vertices.end(),
    []( const auto &a, const auto &b ) { return a.position[1] < b.position[1]; } );
    CHECK( highest->position[1] == Approx( .37f ) );
    CHECK( std::any_of( mesh.vertices.begin(), mesh.vertices.end(), []( const auto &vertex ) {
        return vertex.position[1] < .12f && std::abs( vertex.position[0] ) > .30f;
    } ) );
}

TEST_CASE( "fp3d_status_badges_form_a_column_in_both_3d_views",
           "[fp3d][gpu_presentation][status_badges]" )
{
    SDL_Surface_Ptr surface( CreateSurfaceWithFormat( 0, 128, 128, 32, SDL_PIXELFORMAT_RGBA8888 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    auto set = std::make_shared<tileset>();
    set->create_tile_type( "overlay_male_effect_bleed", tile_type{} );
    set->create_tile_type( "overlay_effect_webbed", tile_type{} );
    fp3d_materials::set_tileset( set, renderer );
    on_out_of_scope cleanup( []() {
        fp3d_materials::release();
    } );

    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 64, 64, 0 );
    auto &ground = scene.cells.emplace_back();
    ground.position = scene.origin + tripoint_rel_ms( 0, -4, 0 );
    ground.kind = fp3d_snapshot::terrain_kind::floor;
    ground.terrain = "t_floor";
    auto &actor = scene.sprites.emplace_back();
    actor.kind = fp3d_snapshot::sprite_kind::character;
    actor.id = "npc_male";
    actor.position = ground.position;
    actor.bleeding = true;
    actor.status_icons = { "overlay_effect_stunned", "overlay_effect_webbed" };

    const bool overhead = GENERATE( false, true );
    const fp3d_camera::pose view = overhead ? fp3d_camera::orbit_pose( {}, 0, -4 ) :
                                  fp3d_camera::pose{ 0.f, 15.f, { 0.f, 0.f, 1.6f } };
    const auto world = fp3d_gpu_world_qa::prepare( scene, view, overhead );
    REQUIRE( world );
    REQUIRE( world->badge_count == 2 );
    const auto &batch = world->batches[world->badge_end - 1];
    REQUIRE( batch.instance_count == 2 );
    const auto screen = [&]( unsigned index ) {
        const auto &offset = world->instances[batch.first_instance + index].offset;
        return fp3d_camera::project( view, 1.f, offset[0], offset[1], offset[2] );
    };
    const auto first = screen( 0 );
    const auto second = screen( 1 );
    REQUIRE( first );
    REQUIRE( second );
    CHECK( ( *first )[0] > 0.f );
    CHECK( ( *first )[0] == Approx( ( *second )[0] ) );
    CHECK( ( *first )[1] > ( *second )[1] );
    CHECK( ( *first )[1] - ( *second )[1] ==
           Approx( .30f * 1.08f / ( ( *first )[2] * fp3d_camera::horizontal_tangent() ) ) );

    actor.is_avatar = true;
    actor.id = "player_male";
    const fp3d_iris::material_id_map entities( { { 123, { "minecraft:player" } } } );
    const auto native = fp3d_gpu_world_qa::prepare( scene, view, overhead );
    auto iris = fp3d_gpu_world_qa::prepare( scene, view, overhead, 512, 512, false, false, false,
                false, nullptr, nullptr, nullptr, false, nullptr, nullptr, 1.f, nullptr, &entities );
    REQUIRE( native );
    REQUIRE( iris );
    if( overhead ) {
        const auto iris_opaque_end = iris->batches.begin() + iris->opaque_batches;
        const auto player = std::find_if( iris->batches.begin(), iris_opaque_end, []( const auto &draw ) {
            return draw.iris_model_id == 123;
        } );
        REQUIRE( player != iris_opaque_end );
        CHECK( player->shadow_caster == fp3d_gpu_world_qa::iris_caster::entity );
        fp3d_gpu_world_qa::assign_iris_terrain_lights( *iris, scene.origin,
                { { actor.position, 3 } }, { { actor.position, 7 } } );
        CHECK( iris->iris_terrain_lights[0].at( player->first_instance ) == 0x73u );
        // Player status icons stay in the overlay pass.
        REQUIRE( iris->badge_end == iris->opaque_batches + 1 );
        CHECK( iris_opaque_end->instance_count == 2 );
        CHECK_FALSE( iris_opaque_end->iris_model_id );

        const auto vrm = fp3d_gpu_world_qa::prepare( scene, view, overhead, 512, 512, false, false,
                         false, false, nullptr, nullptr, nullptr, false, nullptr, nullptr, 1.f,
                         nullptr, nullptr, nullptr, nullptr, false, false, nullptr, true );
        REQUIRE( vrm );
        REQUIRE( vrm->vrm_player_position );
        CHECK( *vrm->vrm_player_position == fp3d_vrm::vec3{ 0.f, 0.f, -4.f } );
        CHECK( vrm->sprite_count == 0 );
        CHECK( vrm->priority_actors.empty() );
        CHECK( vrm->badge_count == native->badge_count );
        CHECK( vrm->badge_count == 2 );

        // Presentation-only avatar movement: native sprite, Iris caster and badges
        // follow the same fractional position, without moving the logical tile.
        const fp3d_camera::offset travel{ -.35f, .2f };
        const auto shifted = fp3d_gpu_world_qa::prepare( scene, view, true, 512, 512,
                             false, false, false, false, nullptr, nullptr, nullptr, false,
                             nullptr, nullptr, 1.f, nullptr, &entities, nullptr, nullptr,
                             false, false, nullptr, false, false, false, travel );
        REQUIRE( shifted );
        const auto shifted_end = shifted->batches.begin() + shifted->opaque_batches;
        const auto shifted_player = std::find_if( shifted->batches.begin(), shifted_end,
        []( const auto &draw ) { return draw.iris_model_id == 123; } );
        REQUIRE( shifted_player != shifted_end );
        const auto &body = shifted->instances[shifted_player->first_instance].offset;
        CHECK( body[0] == Approx( travel.x ) );
        CHECK( body[2] == Approx( -4.f + travel.y ) );
        REQUIRE( shifted->priority_actors.size() == 1 );
        const auto &replay = shifted->instances[shifted->priority_actors.front().first_instance].offset;
        CHECK( replay[0] == Approx( body[0] ) );
        CHECK( replay[2] == Approx( body[2] ) );
        REQUIRE( shifted->readable_actors.size() == 1 );
        const auto &readable = shifted->instances[shifted->readable_actors.front().first_instance];
        CHECK( readable.offset[0] == Approx( body[0] ) );
        CHECK( readable.offset[2] == Approx( body[2] ) );
        CHECK( readable.offset[3] == fp3d_gpu::unlit_cutout( .5f * readable.tint[3] ) );
        CHECK( readable.tint[3] == Approx( .55f ) );
        const auto &badge_before = iris->instances[iris_opaque_end->first_instance].offset;
        const auto &badge_after = shifted->instances[shifted_end->first_instance].offset;
        CHECK( badge_after[0] - badge_before[0] == Approx( travel.x ) );
        CHECK( badge_after[2] - badge_before[2] == Approx( travel.y ) );
        const auto shifted_vrm = fp3d_gpu_world_qa::prepare( scene, view, true, 512, 512,
                                 false, false, false, false, nullptr, nullptr, nullptr, false,
                                 nullptr, nullptr, 1.f, nullptr, nullptr, nullptr, nullptr,
                                 false, false, nullptr, true, false, false, travel );
        REQUIRE( shifted_vrm );
        CHECK( shifted_vrm->vrm_player_position == vrm->vrm_player_position );
        CHECK( actor.position == ground.position );
    } else {
        CHECK( iris->sprite_count == 0 );
        CHECK( iris->readable_actors.empty() );
        CHECK( iris->batches.size() == iris->blend_end );
    }
}

TEST_CASE( "fp3d_modeled_fence_keeps_the_adjacent_ground_texture",
           "[fp3d][gpu_presentation]" )
{
    SDL_Surface_Ptr surface( CreateSurfaceWithFormat( 0, 128, 128, 32, SDL_PIXELFORMAT_RGBA8888 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    fp3d_materials::set_tileset( std::make_shared<tileset>(), renderer );
    on_out_of_scope cleanup( []() { fp3d_materials::release(); } );

    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 64, 64, 0 );
    auto &fence = scene.cells.emplace_back();
    fence.position = scene.origin + tripoint_rel_ms( 0, -3, 0 );
    fence.terrain = "t_privacy_fence";
    fence.kind = fp3d_snapshot::terrain_kind::fence;
    auto &ground = scene.cells.emplace_back();
    ground.position = scene.origin + tripoint_rel_ms( 0, -4, 0 );
    ground.terrain = "t_grass";
    fp3d_camera::pose view;
    view.eye.height = 1.65f;
    const auto world = fp3d_gpu_world_qa::prepare( scene, view, false, 512, 512, true );
    REQUIRE( world );
    const auto uv = fp3d_materials::lookup_gpu( "t_grass" );
    REQUIRE( uv );
    const std::array<float, 4> rect{ uv->left, uv->top, uv->right, uv->bottom };
    CHECK( std::count_if( world->instances.begin(), world->instances.end(), [&]( const auto &instance ) {
        return instance.offset[0] == 0.f && instance.offset[1] == 0.f && instance.offset[2] == -3.f &&
               instance.offset[3] == 0.f && instance.uv_rect == rect;
    } ) == 1 );
}

TEST_CASE( "fp3d_broken_window_textures_the_surround_and_floor",
           "[fp3d][gpu_presentation][windows]" )
{
    SDL_Surface_Ptr surface( CreateSurfaceWithFormat( 0, 128, 128, 32, SDL_PIXELFORMAT_RGBA8888 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    fp3d_materials::set_tileset( std::make_shared<tileset>(), renderer );
    on_out_of_scope cleanup( []() {
        fp3d_materials::release();
    } );

    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 64, 64, 0 );
    const bool north_south = GENERATE( false, true );
    const auto along = north_south ? tripoint_rel_ms::south : tripoint_rel_ms::east;
    const auto across = north_south ? tripoint_rel_ms::east : tripoint_rel_ms::south;
    const auto center = scene.origin + tripoint_rel_ms( 0, -3, 0 );
    auto &window = scene.cells.emplace_back();
    window.position = center;
    window.kind = fp3d_snapshot::terrain_kind::window;
    window.terrain = GENERATE( "t_window_frame", "t_vitrified_window_frame" );
    window.pane = fp3d_snapshot::window_pane::opening;
    for( int direction : { -1, 1 } ) {
        auto &adjacent = scene.cells.emplace_back();
        adjacent.position = center + along * direction;
        adjacent.kind = fp3d_snapshot::terrain_kind::window;
        adjacent.terrain = "t_window_open";
        adjacent.pane = fp3d_snapshot::window_pane::opening;
    }
    const auto add_wall = [&]( const tripoint_abs_ms &position, const char *id ) {
        auto &wall = scene.cells.emplace_back();
        wall.position = position;
        wall.kind = fp3d_snapshot::terrain_kind::wall;
        wall.terrain = id;
    };
    add_wall( center + along * 2, "t_wall_wood" );
    scene.cells.back().wood_wall_tile = { 4, north_south ? 0 : 1 };
    const std::string wood_key = fp3d_materials::terrain_key( scene.cells.back() );
    add_wall( center + across, "t_wall" );

    fp3d_camera::pose view;
    view.eye.height = 1.65f;
    const auto world = fp3d_gpu_world_qa::prepare( scene, view, false, 512, 512, true );
    REQUIRE( world );
    CHECK( world->window_count == 3 );
    CHECK( world->pane_count == 0 );

    const auto at_window = []( const fp3d_gpu::mesh_instance &instance ) {
        return instance.offset[0] == 0.f && instance.offset[1] == 0.f && instance.offset[2] == -3.f;
    };
    for( const auto &material : { wood_key, std::string( "t_floor" ) } ) {
        CAPTURE( material );
        const auto uv = fp3d_materials::lookup_gpu( material );
        REQUIRE( uv );
        const std::array<float, 4> rect{ uv->left, uv->top, uv->right, uv->bottom };
        CHECK( std::count_if( world->instances.begin(), world->instances.end(), [&]( const auto &instance ) {
            return at_window( instance ) && instance.offset[3] == 0.f && instance.uv_rect == rect;
        } ) == 1 );
    }
    CHECK( std::count_if( world->instances.begin(), world->instances.end(), [&]( const auto &instance ) {
        return at_window( instance ) && instance.offset[3] == 1.f;
    } ) == 1 );

    scene.cells.front().terrain = "t_window";
    scene.cells.front().pane = fp3d_snapshot::window_pane::glazed;
    auto &plant = scene.cells.emplace_back();
    plant.position = scene.origin + tripoint_rel_ms( -2, -3, 0 );
    plant.vegetation = plant.terrain = "t_tree";
    plant.vegetation_height = 3.2f;
    const fp3d_iris::material_id_map iris_materials( {
        { 150, { "cdda:t_wall_wood" } },
        { 151, { "oak_leaves" } },
    } );
    const fp3d_iris::material_id_map iris_glass( { { 152, { "glass" } } } );
    const auto iris_world = fp3d_gpu_world_qa::prepare( scene, view, false, 512, 512, true, false,
                            false, false, nullptr, nullptr, nullptr, false, nullptr, nullptr, 1.f,
                            &iris_materials, nullptr, nullptr, &iris_glass );
    REQUIRE( iris_world );
    CHECK( iris_world->pane_count == 1 );
    const auto opaque_end = iris_world->batches.begin() + iris_world->opaque_batches;
    CHECK( std::any_of( iris_world->batches.begin(), opaque_end, [&]( const auto &draw ) {
        if( draw.iris_terrain_material != 150 ) {
            return false;
        }
        const auto first = iris_world->instances.begin() + draw.first_instance;
        return std::any_of( first, first + draw.instance_count, at_window );
    } ) );
    CHECK( std::any_of( iris_world->batches.begin(), opaque_end, []( const auto &draw ) {
        return draw.iris_terrain_material == 151 && !draw.iris_terrain_solid;
    } ) );
    CHECK( std::none_of( iris_world->batches.begin(), opaque_end, []( const auto &draw ) {
        return draw.iris_terrain_material == 152;
    } ) );
    REQUIRE( iris_world->has_iris_glass );
    const auto first_blended = iris_world->batches.begin() + iris_world->badge_end;
    const auto last_blended = iris_world->batches.begin() + iris_world->blend_end;
    CHECK( std::count_if( first_blended, last_blended, []( const auto &draw ) {
        return draw.iris_glass_material == 152;
    } ) == 1 );
    const auto glazing = std::find_if( first_blended, last_blended, []( const auto &draw ) {
        return draw.iris_glass_material == 152;
    } );
    REQUIRE( glazing != last_blended );
    const auto glass_uv = fp3d_materials::lookup_gpu( fp3d_materials::iris_glass_texture );
    REQUIRE( glass_uv );
    const auto &instance = iris_world->instances.at( glazing->first_instance );
    const float u = ( glass_uv->left + glass_uv->right ) / 2.f;
    const float v = ( glass_uv->top + glass_uv->bottom ) / 2.f;
    CHECK( instance.uv_rect == std::array<float, 4>{ u, v, u, v } );
    CHECK( instance.tint[3] == Approx( .32f ) );
    const fp3d_iris::material_id_map tinted_materials( {
        { 150, { "glass_pane" } }, { 151, { "tinted_glass" } }, { 152, { "cdda:t_door_glass_frosted_c" } }
    } );
    CHECK( fp3d_iris::glass_material_id( tinted_materials, "t_window" ) == 150 );
    CHECK( fp3d_iris::glass_material_id( tinted_materials, "t_vitrified_wall_glass" ) == 151 );
    CHECK( fp3d_iris::glass_material_id( tinted_materials, "t_door_glass_frosted_c" ) == 152 );
    const fp3d_iris::material_id_map stained_only( { { 10079, { "white_stained_glass" } } } );
    CHECK( fp3d_iris::glass_material_id( stained_only, "t_window" ) == 10079 );
    const fp3d_iris::material_id_map colored( { { 10081, { "red_stained_glass" } },
                                               { 10080, { "glass" } } } );
    CHECK( fp3d_iris::glass_material_id( colored, "t_window_stained_red" ) == 10081 );
    CHECK( fp3d_iris::glass_material_id( colored, "t_door_glass_red_c" ) == 10080 );
    const auto red = fp3d_iris::stained_glass_tint( "t_window_stained_red" );
    REQUIRE( red );
    CHECK( ( *red )[0] > ( *red )[1] );
}

TEST_CASE( "fp3d_shader_pack_glass_uses_neutral_native_blending",
           "[fp3d][gpu_presentation][iris][nogame]" )
{
    using namespace fp3d_gpu_world_qa;
    SDL_Surface_Ptr surface( CreateSurfaceWithFormat( 0, 128, 128, 32, SDL_PIXELFORMAT_RGBA8888 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    fp3d_materials::set_tileset( std::make_shared<tileset>(), renderer );
    on_out_of_scope cleanup( []() {
        fp3d_materials::release();
    } );

    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 64, 64, 0 );
    const auto tile = [&]( int x, kind type, const char *id ) -> fp3d_snapshot::cell & {
        auto &entry = scene.cells.emplace_back();
        entry.position = scene.origin + tripoint_rel_ms( x, -8, 0 );
        entry.kind = type;
        entry.terrain = id;
        return entry;
    };
    tile( -4, kind::window, "t_window_stained_red" ).pane = fp3d_snapshot::window_pane::glazed;
    tile( -3, kind::glass, "t_door_glass_frosted_c" );
    tile( -2, kind::glass, "t_vitrified_wall_glass" );
    tile( -1, kind::fence, "t_glass_railing" );
    tile( 0, kind::floor, "t_glass_roof" );
    tile( 1, kind::window, "t_window_frame" );
    tile( 2, kind::glass, "t_broken_glass_wall_floor" );
    tile( 3, kind::open_door, "t_broken_glass_door_door_frame" );
    auto &cabinet = tile( 4, kind::floor, "t_floor" );
    cabinet.furniture = fp3d_furniture::model{ "f_glass_cabinet",
                        fp3d_furniture::kind::udp_glass_cabinet };
    tile( 5, kind::window, "t_curtains" ).pane = fp3d_snapshot::window_pane::covered;
    auto &vehicle = scene.vehicles.emplace_back();
    vehicle.origin = scene.origin + tripoint_rel_ms( 0, -6, 0 );
    auto &windshield = vehicle.parts.emplace_back();
    windshield.id = "windshield";
    windshield.kind = fp3d_vehicle::role::window;

    fp3d_camera::pose view;
    view.eye.height = 1.65f;
    const fp3d_iris::material_id_map materials( { { 150, { "glass" } }, { 151, { "red_stained_glass" } } } );
    const auto world = prepare( scene, view, false, 512, 512, true, false, false, false,
                                nullptr, nullptr, nullptr, false, nullptr, &scene.cells.back().position,
                                1.f, &materials, nullptr, nullptr, &materials, false, true, &materials );
    REQUIRE( world );
    REQUIRE( world->vehicle_pane_count == 1 );
    CHECK_FALSE( world->has_iris_glass );
    const auto glass_uv = fp3d_materials::lookup_gpu( fp3d_materials::iris_glass_texture );
    REQUIRE( glass_uv );
    const float u = ( glass_uv->left + glass_uv->right ) / 2.f;
    const float v = ( glass_uv->top + glass_uv->bottom ) / 2.f;
    std::set<int> glass_cells;
    std::set<int> transmitting_cells;
    bool vehicle_glass = false;
    for( size_t i = 0; i < world->batches.size(); ++i ) {
        const auto &draw = world->batches[i];
        if( !draw.clear_glass ) {
            continue;
        }
        CAPTURE( i );
        CHECK( i >= world->badge_end );
        CHECK( i < world->blend_end );
        CHECK_FALSE( draw.resident );
        const auto &instance = world->instances.at( draw.first_instance );
        const auto channel = instance.tint[0];
        CHECK( instance.tint == std::array<float, 4>{ channel, channel, channel,
               draw.shadow_caster == iris_caster::entity ? 1.f : clear_glass_opacity } );
        CHECK( instance.offset[3] == 2.f );
        const bool vehicle_pane = draw.shadow_caster == iris_caster::entity;
        vehicle_glass |= vehicle_pane;
        if( !vehicle_pane ) {
            glass_cells.insert( static_cast<int>( instance.offset[0] ) );
            if( draw.iris_glass_material ) {
                transmitting_cells.insert( static_cast<int>( instance.offset[0] ) );
            }
        } else {
            CHECK( draw.iris_glass_material == 150 );
        }
        if( draw.iris_glass_material ) {
            CHECK( draw.iris_glass_material == 150 );
            CHECK( instance.uv_rect == std::array<float, 4>{ u, v, u, v } );
        }
        for( size_t j = 0; j < draw.index_count; ++j ) {
            const auto &vertex = world->geometry.vertices.at( world->geometry.indices.at( draw.first_index + j ) );
            CHECK( vertex.color == std::array<float, 4>{ 1.f, 1.f, 1.f,
                   vehicle_pane ? clear_glass_opacity : 1.f } );
        }
    }
    CHECK( glass_cells == std::set<int>{ -4, -3, -2, -1, 0, 1, 2, 3, 4 } );
    CHECK( transmitting_cells == std::set<int>{ -4, -3, -2, -1, 0, 4 } );
    CHECK( vehicle_glass );
}

TEST_CASE( "fp3d_iris_landscape_skylight_is_independent_of_local_light_volume",
           "[fp3d][iris][iris_landscape_light][nogame]" )
{
    using namespace fp3d_gpu_world_qa;
    prepared_world world;
    world.instances.resize( 3 );
    world.instances[0].offset = { 150.f, 0.f, 120.f, 0.f };
    world.instances[1].offset = { 150.f, 12.f, 120.f, 0.f };
    world.instances[2].offset = { 1.f, 0.f, 1.f, 0.f };
    for( Uint32 i = 0; i < 3; ++i ) {
        batch draw{ 0, 6, i, 1 };
        draw.iris_terrain_material = -1;
        draw.iris_landscape_exterior = i < 2;
        world.batches.push_back( draw );
    }
    world.opaque_batches = 3;
    assign_iris_terrain_lights( world, tripoint_abs_ms( 64, 64, 0 ), {}, {} );
    CHECK( world.iris_terrain_lights[0] == std::vector<Uint32>{ 0xf0u, 0xf0u, 0u } );
    model_key local{ shape::landscape_ground, 1.f, 1.f };
    auto distant = local;
    distant.iris_landscape_exterior = true;
    CHECK( ( local < distant || distant < local ) );
}

TEST_CASE( "fp3d_iris_resident_compute_matches_cpu_light_encoding",
           "[.][iris_resident_gpu_light]" )
{
    using namespace fp3d_gpu_world_qa;
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    struct video_scope {
        ~video_scope() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); }
    } video;
    std::unique_ptr<SDL_GPUDevice, decltype( &SDL_DestroyGPUDevice )> device(
        SDL_CreateGPUDevice( SDL_GPU_SHADERFORMAT_DXIL, true, "direct3d12" ), SDL_DestroyGPUDevice );
    INFO( SDL_GetError() );
    REQUIRE( device );
    prepared_world world;
    world.resident_geometry = std::make_shared<const fp3d_geometry::mesh>();
    world.resident_to_scene = { -.75f, .2f, .5f };
    std::vector<fp3d_gpu::mesh_instance> pages( 64 );
    pages[60].offset = { -1.5f, 0.f, -.9f, 0.f };
    pages[61].offset = { 2.f, -fp3d_camera::floor_height, 1.f, 0.f };
    pages[62].offset = { 3.f, 0.f, 2.f, 0.f };
    pages[63].offset = { 100.f, 0.f, 100.f, 0.f };
    world.resident_pages = std::make_shared<const std::vector<fp3d_gpu::mesh_instance>>( pages );
    world.resident_page_revision = std::make_shared<const fp3d_gpu::instance_page_revision>();
    world.resident_instances.resize( 3 );
    world.resident_instances[0].offset = { 0.f, fp3d_camera::floor_height, -3.f, 0.f };
    world.resident_instances[1].offset = { 4.f, 0.f, 4.f, 0.f };
    world.resident_instances[2].offset = { 150.f, 0.f, 150.f, 0.f };
    world.resident_instance_count = 7;
    const tripoint_abs_ms origin( 64, -64, -2 );
    fp3d_iris::block_light_levels block, sky;
    for( Uint32 i = 60; i < 67; ++i ) {
        batch draw{ 0, 6, i, 1 };
        draw.resident = true;
        draw.paged_instances = i < 64;
        draw.iris_terrain_material = -1;
        draw.iris_wall_face_light = i == 61 || i == 64;
        draw.iris_landscape_exterior = i == 63 || i == 66;
        draw.iris_overhead_occluded = i % 2 == 0;
        world.batches.push_back( draw );
        if( !draw.iris_landscape_exterior ) {
            const auto &instance = i < 64 ? pages[i] : world.resident_instances[i - 64];
            const auto cell = iris_light_cell( instance.offset, world.resident_to_scene, origin );
            block[cell] = static_cast<std::uint8_t>( i % 15 );
            sky[cell] = 7;
            sky[cell + tripoint_rel_ms( 1, 0, 0 )] = 15;
            sky[cell + tripoint_rel_ms( -1, 0, 0 )] = 2;
            sky[cell + tripoint_rel_ms( 0, 1, 0 )] = 10;
            sky[cell + tripoint_rel_ms::above] = 12;
        }
    }
    world.opaque_batches = world.batches.size();
    const auto volume = fp3d_iris::capture_light_volume( origin, block, sky );
    REQUIRE( volume );
    fp3d_iris::resident_light_compute compute;
    fp3d_gpu::upload_buffer instances;
    SDL_GPUTransferBufferCreateInfo transfer{};
    transfer.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    transfer.size = 67 * sizeof( Uint32 );
    const auto release = [&]( SDL_GPUTransferBuffer *buffer ) {
        SDL_ReleaseGPUTransferBuffer( device.get(), buffer );
    };
    std::unique_ptr<SDL_GPUTransferBuffer, decltype( release )> readback(
        SDL_CreateGPUTransferBuffer( device.get(), &transfer ), release );
    REQUIRE( readback );
    for( int frame = 0; frame < 2; ++frame ) {
        world.iris_gpu_resident_lights = false;
        if( frame == 1 ) {
            world.resident_to_scene[0] += 1.f;
        }
        assign_iris_terrain_lights( world, origin, block, sky );
        const auto expected = world.iris_terrain_lights[1];
        REQUIRE( expected.size() == 67 );
        REQUIRE( stage_resident_instances( device.get(), world, instances ) );
        REQUIRE( stage_resident_iris_compute( device.get(), compute, world, origin, *volume ) );
        auto *command = SDL_AcquireGPUCommandBuffer( device.get() );
        REQUIRE( command );
        auto *copy = SDL_BeginGPUCopyPass( command );
        REQUIRE( copy );
        REQUIRE( instances.record_delta( copy ) );
        REQUIRE( compute.record_uploads( copy ) );
        SDL_EndGPUCopyPass( copy );
        REQUIRE( compute.dispatch( command, instances.get() ) );
        copy = SDL_BeginGPUCopyPass( command );
        REQUIRE( copy );
        const SDL_GPUBufferRegion src{ compute.output(), 0, transfer.size };
        const SDL_GPUTransferBufferLocation dst{ readback.get(), 0 };
        SDL_DownloadFromGPUBuffer( copy, &src, &dst );
        SDL_EndGPUCopyPass( copy );
        auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence( command );
        REQUIRE( fence );
        REQUIRE( SDL_WaitForGPUFences( device.get(), true, &fence, 1 ) );
        SDL_ReleaseGPUFence( device.get(), fence );
        const auto *result = static_cast<const Uint32 *>( SDL_MapGPUTransferBuffer( device.get(), readback.get(), false ) );
        REQUIRE( result );
        for( size_t i = 60; i < 67; ++i ) {
            CAPTURE( frame, i );
            CHECK( result[i] == expected[i] );
        }
        SDL_UnmapGPUTransferBuffer( device.get(), readback.get() );
        instances.commit_delta();
        compute.commit();
        world.iris_gpu_resident_lights = true;
        assign_iris_terrain_lights( world, origin, block, sky );
        CHECK( world.iris_terrain_lights[1].empty() );
    }
    world.batches.push_back( world.batches.front() );
    ++world.opaque_batches;
    CHECK_FALSE( stage_resident_iris_compute( device.get(), compute, world, origin, *volume ) );
}

TEST_CASE( "fp3d_iris_wall_faces_receive_adjacent_sky_without_lighting_the_room",
           "[fp3d][iris][iris_wall_face_light][nogame]" )
{
    using namespace fp3d_gpu_world_qa;
    const tripoint_abs_ms wall( 64, 64, 0 );
    const fp3d_iris::block_light_levels block{ { wall, 3 } };
    const fp3d_iris::block_light_levels sky{
        { wall + tripoint_rel_ms( 1, 0, 0 ), 15 },
        { wall + tripoint_rel_ms( -1, 0, 0 ), 2 },
        { wall + tripoint_rel_ms( 0, 1, 0 ), 10 },
        { wall + tripoint_rel_ms::above, 12 }
    };
    const auto word = iris_wall_surface_lights( wall, block, sky, false );
    CHECK( word == 0x8c0a2f03u );
    CHECK( iris_wall_surface_lights( wall, block, sky, true ) == ( word | 0x10000000u ) );
    CHECK( iris_light_at( wall, block, sky ) == 3 );
    CHECK( iris_wall_surface_lights( wall, {}, {}, false ) == 0x80000000u );
}

TEST_CASE( "fp3d_iris_lights_cross_glass_panels_and_skylights", "[fp3d][iris][nogame]" )
{
    using namespace fp3d_iris;
    using namespace fp3d_snapshot;
    scene_snapshot scene;
    const tripoint_abs_ms room( 64, 64, 0 );
    const auto roof = room + tripoint_rel_ms::above;
    const auto window = room + tripoint_rel_ms::east;
    const auto outside = window + tripoint_rel_ms::east;
    scene.cells.resize( 4 );
    scene.cells[0].position = room;
    scene.cells[0].ceiling_present = true;
    scene.cells[1].position = roof;
    scene.cells[1].terrain = "t_glass_roof";
    scene.cells[2].position = window;
    scene.cells[2].kind = terrain_kind::window;
    scene.cells[2].pane = window_pane::glazed;
    scene.cells[3].position = outside;
    scene.lights.push_back( { roof, light_kind::fixture, 15.f, 1.2f, {} } );
    const std::vector<block_light_source> skylight{ { roof, max_block_light }, { outside, max_block_light } };
    CHECK( light_level_at( scene_sky_light( scene, skylight ), room ) == max_block_light - glass_light_loss );
    CHECK( light_level_at( scene_block_light( scene, 15.f ), room ) == max_block_light - glass_light_loss );
    scene.cells[1].terrain = "t_flat_roof";
    CHECK( light_level_at( scene_block_light( scene, 15.f ), room ) == 0 );
    CHECK( light_level_at( scene_sky_light( scene, skylight ), room ) == max_block_light - glass_light_loss - 1 );
    scene.cells[2].pane = window_pane::covered;
    CHECK( light_level_at( scene_sky_light( scene, skylight ), room ) == 0 );

    // A glass roof outside the snapshot can still supply a verified sky source below the pane.
    scene.cells.erase( scene.cells.begin() + 1, scene.cells.end() );
    scene.cells[0].glass_ceiling = true;
    const std::vector<block_light_source> through_roof{ { room, max_block_light - glass_light_loss } };
    CHECK( light_level_at( scene_sky_light( scene, through_roof ), room ) == max_block_light - glass_light_loss );
}

TEST_CASE( "fp3d_iris_routes_opaque_furniture_doors_walls_and_other_world_models",
           "[fp3d][gpu_presentation][iris]" )
{
    using namespace fp3d_gpu_world_qa;
    SDL_Surface_Ptr surface( CreateSurfaceWithFormat( 0, 128, 128, 32, SDL_PIXELFORMAT_RGBA8888 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    fp3d_materials::set_tileset( std::make_shared<tileset>(), renderer );
    on_out_of_scope cleanup( []() {
        fp3d_materials::release();
    } );
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 64, 64, 0 );
    const auto tile = [&]( int x, kind type, const char *id ) -> fp3d_snapshot::cell & {
        auto &entry = scene.cells.emplace_back();
        entry.position = scene.origin + tripoint_rel_ms( x, -4, 0 );
        entry.kind = type;
        entry.terrain = id;
        return entry;
    };
    auto &floor = tile( 0, kind::floor, "t_floor" );
    floor.furniture = fp3d_furniture::describe( "f_sign_stop" );
    REQUIRE( floor.furniture );
    tile( -1, kind::closed_door, "t_door_c" );
    tile( 1, kind::open_door, "t_door_o" );
    tile( 2, kind::wall, "t_wall" );
    tile( -2, kind::floor, "t_radio_tower" );
    const fp3d_iris::material_id_map materials( {
        { 101, { "cdda:f_sign_stop" } }, { 102, { "cdda:t_door_c" } },
        { 103, { "cdda:t_door_o" } }, { 104, { "cdda:t_wall" } },
        { 105, { "cdda:t_radio_tower" } }, { 106, { "cdda:t_floor" } }
    } );
    fp3d_camera::pose view;
    view.eye.height = 1.65f;
    const auto old = prepare( scene, view, false, 512, 512, true );
    REQUIRE( old );
    CHECK_FALSE( fp3d_materials::lookup_gpu( fp3d_materials::solid_white_texture ) );
    const auto world = prepare( scene, view, false, 512, 512, true, false, false, false,
                                nullptr, nullptr, nullptr, true, nullptr, nullptr, 1.f, &materials );
    REQUIRE( world );
    CHECK( world->door_count == old->door_count );
    CHECK( world->furniture_count == old->furniture_count );
    const auto white = fp3d_materials::lookup_gpu( fp3d_materials::solid_white_texture );
    REQUIRE( white );
    const auto end = world->batches.begin() + world->opaque_batches;
    for( int material : { 101, 102, 103, 104, 105, 106 } ) {
        CAPTURE( material );
        const auto draw = std::find_if( world->batches.begin(), end, [&]( const batch &value ) {
            return value.iris_terrain_material == material;
        } );
        REQUIRE( draw != end );
        CHECK( draw->index_count > 0 );
        if( material == 101 || material == 105 ) {
            CHECK( draw->iris_terrain_solid );
            CHECK( world->instances.at( draw->first_instance ).uv_rect ==
                   std::array<float, 4>{ white->left, white->top, white->right, white->bottom } );
        }
        if( material == 101 ) {
            CHECK( draw->iris_model_id == material );
            CHECK( draw->shadow_caster == iris_caster::block );
        }
    }
}

TEST_CASE( "fp3d_vehicle_roof_mask_tracks_actual_roof_geometry", "[fp3d][actor_roof]" )
{
    using fp3d_vehicle::role;
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 64, 64, 0 );
    auto &vehicle = scene.vehicles.emplace_back();
    vehicle.origin = scene.origin;
    const auto add = [&]( role kind, const char *id, int x, bool broken = false ) {
        auto &part = vehicle.parts.emplace_back();
        part.kind = kind;
        part.id = id;
        part.mount_x = x;
        part.native_position = scene.origin + tripoint_rel_ms( x, 0, 0 );
        part.broken = broken;
    };
    add( role::frame, "frame", 0 );
    add( role::roof, "roof", 0 );
    add( role::frame, "frame", 2 );
    add( role::roof, "roof", 2, true );
    add( role::seat, "seat", 4 );
    const auto check = [&]( bool has_roof ) {
        fp3d_geometry::mesh mesh;
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 640, 480, mesh, ranges );
        CHECK( std::any_of( ranges.begin(), ranges.end(), []( const auto &range ) {
            return range.actor_roof_occluder;
        } ) == has_roof );
        REQUIRE( std::any_of( ranges.begin(), ranges.end(), []( const auto &range ) {
            return !range.actor_roof_occluder;
        } ) );
    };
    check( true );
    vehicle.parts.erase( std::remove_if( vehicle.parts.begin(), vehicle.parts.end(),
    []( const auto &part ) {
        return part.kind == role::roof;
    } ), vehicle.parts.end() );
    check( false );
}

TEST_CASE( "fp3d_steering_wheel_uses_lit_vehicle_geometry", "[fp3d][gpu_presentation][vehicle]" )
{
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 64, 64, 0 );
    auto &vehicle = scene.vehicles.emplace_back();
    vehicle.origin = scene.origin;
    auto &controls = vehicle.parts.emplace_back();
    controls.id = "controls";

    fp3d_geometry::mesh mesh;
    std::vector<fp3d_geometry::draw_range> ranges;
    const auto projection = fp3d_gpu_camera_math::clip_from_world( {} );
    REQUIRE( projection );
    const auto counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, *projection, 640, 480,
                        mesh, ranges );
    CHECK( counts.modular_parts == 1 );
    REQUIRE_FALSE( mesh.vertices.empty() );
    REQUIRE_FALSE( ranges.empty() );
    for( const auto &range : ranges ) {
        CHECK_FALSE( range.textured );
        CHECK_FALSE( range.unlit );
    }
    const auto top = std::max_element( mesh.vertices.begin(), mesh.vertices.end(),
    []( const auto &a, const auto &b ) { return a.position[1] < b.position[1]; } );
    CHECK( top->position[1] > 1.2f );

    fp3d_geometry::mesh rotated;
    ranges.clear();
    vehicle.angle_degrees = 90;
    fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, *projection, 640, 480, rotated, ranges );
    REQUIRE( rotated.indices == mesh.indices );
    REQUIRE( rotated.vertices.size() == mesh.vertices.size() );
    const auto &before = mesh.vertices.front().position;
    const auto &after = rotated.vertices.front().position;
    CHECK( after[0] == Approx( -before[2] ) );
    CHECK( after[1] == before[1] );
    CHECK( after[2] == Approx( before[0] ) );

    auto upper = vehicle;
    upper.origin += tripoint_rel_ms( 3, -2, 1 );
    scene.vehicles.push_back( upper );
    std::vector<fp3d_vehicle::gpu_vehicle_draw_group> groups;
    fp3d_geometry::mesh both;
    ranges.clear();
    fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, *projection, 640, 480, both, ranges,
            nullptr, &groups );
    REQUIRE( groups.size() == 2 );
    REQUIRE( ranges.size() == 2 );
    CHECK( groups[0].origin == scene.origin );
    CHECK( groups[1].origin == upper.origin );
    CHECK( ranges[groups[1].first_range].first_index == rotated.indices.size() );
}

TEST_CASE( "fp3d_curtain_peek_blends_only_the_window_being_used",
           "[fp3d][gpu_presentation][windows]" )
{
    using namespace fp3d_gpu_world_qa;
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 64, 64, 0 );
    for( int x = 0; x < 2; ++x ) {
        auto &cell = scene.cells.emplace_back();
        cell.position = scene.origin + tripoint_rel_ms( x, -2, 0 );
        cell.terrain = "t_curtains";
        cell.kind = fp3d_snapshot::terrain_kind::window;
        cell.pane = fp3d_snapshot::window_pane::covered;
    }
    fp3d_camera::pose view;
    view.eye.height = 1.65f;
    const auto render = [&]( const tripoint_abs_ms *peek ) {
        return prepare( scene, view, false, 512, 512, false, false, false, false,
                        nullptr, nullptr, nullptr, false, nullptr, peek );
    };
    const auto normal = render( nullptr );
    const auto peeking = render( &scene.cells.front().position );
    REQUIRE( normal );
    REQUIRE( peeking );
    CHECK( normal->pane_count == 0 );
    CHECK( peeking->pane_count == 1 );
}

TEST_CASE( "fp3d_iris_gpu_frustum_preserves_instance_and_shadow_commands",
           "[.][iris_gpu_frustum]" )
{
    using namespace fp3d_gpu_world_qa;
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    struct video_scope {
        ~video_scope() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); }
    } video;
    std::unique_ptr<SDL_GPUDevice, decltype( &SDL_DestroyGPUDevice )> device(
        SDL_CreateGPUDevice( SDL_GPU_SHADERFORMAT_DXIL, true, "direct3d12" ), SDL_DestroyGPUDevice );
    INFO( SDL_GetError() );
    REQUIRE( device );
    prepared_world world;
    world.camera.elements = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    auto mesh = std::make_shared<fp3d_geometry::mesh>();
    mesh->vertices.resize( 3 );
    mesh->vertices[0].position = { -.25f, -.25f, .25f };
    mesh->vertices[1].position = { .25f, -.25f, .25f };
    mesh->vertices[2].position = { 0.f, .25f, .25f };
    mesh->indices = { 0, 1, 2 };
    world.resident_geometry = mesh;
    auto pages = std::make_shared<std::vector<fp3d_gpu::mesh_instance>>( 64 );
    ( *pages )[60].offset = { 20.f, 0.f, 0.f, 0.f };
    ( *pages )[61].offset = { 0.f, 0.f, 0.f, 0.f };
    ( *pages )[62].offset = { 1.7f, 0.f, 0.f, 0.f };
    ( *pages )[63].offset = { -20.f, 0.f, 0.f, 0.f };
    world.resident_pages = pages;
    world.resident_page_revision = std::make_shared<const fp3d_gpu::instance_page_revision>();
    world.resident_instances.resize( 3 );
    world.resident_instances[0].offset = { 20.f, 0.f, 0.f, 0.f };
    world.resident_instances[1].offset = { 20.f, 0.f, 0.f, 0.f };
    world.resident_instances[2].offset = { 20.f, 0.f, 0.f, 0.f };
    world.resident_instance_count = 7;
    world.batches = { { 0, 3, 60, 1, true, true }, { 0, 3, 61, 1, true, true },
        { 0, 3, 62, 2, true, true }, { 0, 3, 64, 1, true }, { 0, 3, 65, 1, true },
        { 0, 3, 66, 1, true }, { 0, 3, 0, 1 } };
    for( auto &draw : world.batches ) {
        draw.iris_terrain_material = -1;
        draw.iris_terrain_solid = true;
    }
    world.batches[4].iris_plant_exposed = true;
    world.batches[5].horizons = true;
    world.opaque_batches = 6;
    iris_frustum_pass frustum( device.get() );
    fp3d_gpu::upload_buffer instances, commands;
    std::vector<SDL_GPUIndexedIndirectDrawCommand> original;
    SDL_GPUTransferBufferCreateInfo transfer{};
    transfer.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    const Uint32 command_bytes = world.batches.size() * sizeof( SDL_GPUIndexedIndirectDrawCommand );
    transfer.size = command_bytes * 2;
    const auto release = [&]( SDL_GPUTransferBuffer *buffer ) {
        SDL_ReleaseGPUTransferBuffer( device.get(), buffer );
    };
    std::unique_ptr<SDL_GPUTransferBuffer, decltype( release )> readback(
        SDL_CreateGPUTransferBuffer( device.get(), &transfer ), release );
    REQUIRE( readback );
    for( int frame = 0; frame < 2; ++frame ) {
        world.resident_to_scene[0] = frame ? -20.f : 0.f;
        REQUIRE( stage_resident_instances( device.get(), world, instances ) );
        REQUIRE( stage_draws( device.get(), world, commands, &original, true ) );
        REQUIRE( frustum.stage( world ) );
        auto *cmd = SDL_AcquireGPUCommandBuffer( device.get() );
        REQUIRE( cmd );
        auto *copy = SDL_BeginGPUCopyPass( cmd );
        REQUIRE( copy );
        REQUIRE( instances.record_delta( copy ) );
        REQUIRE( commands.record_delta( copy ) );
        REQUIRE( frustum.record_upload( copy ) );
        SDL_EndGPUCopyPass( copy );
        auto *filtered = frustum.record( cmd, commands.get(), instances.get() );
        REQUIRE( filtered );
        copy = SDL_BeginGPUCopyPass( cmd );
        REQUIRE( copy );
        const SDL_GPUBufferRegion src{ filtered, 0, command_bytes };
        const SDL_GPUBufferRegion shadow{ commands.get(), 0, command_bytes };
        const SDL_GPUTransferBufferLocation dst{ readback.get(), 0 };
        const SDL_GPUTransferBufferLocation shadow_dst{ readback.get(), command_bytes };
        SDL_DownloadFromGPUBuffer( copy, &src, &dst );
        SDL_DownloadFromGPUBuffer( copy, &shadow, &shadow_dst );
        SDL_EndGPUCopyPass( copy );
        auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence( cmd );
        REQUIRE( fence );
        REQUIRE( SDL_WaitForGPUFences( device.get(), true, &fence, 1 ) );
        SDL_ReleaseGPUFence( device.get(), fence );
        const auto *result = static_cast<const SDL_GPUIndexedIndirectDrawCommand *>(
                                 SDL_MapGPUTransferBuffer( device.get(), readback.get(), false ) );
        REQUIRE( result );
        const std::array<Uint32, 7> visible = frame ? std::array<Uint32, 7>{ 1, 0, 0, 1, 1, 1, 1 } :
                                             std::array<Uint32, 7>{ 0, 1, 2, 0, 1, 1, 1 };
        for( size_t i = 0; i < original.size(); ++i ) {
            CAPTURE( frame, i );
            auto expected = original[i];
            expected.num_instances = visible[i];
            CHECK( std::memcmp( &result[i], &expected, sizeof( expected ) ) == 0 );
            CHECK( std::memcmp( &result[i + original.size()], &original[i], sizeof( expected ) ) == 0 );
        }
        SDL_UnmapGPUTransferBuffer( device.get(), readback.get() );
        instances.commit_delta();
        commands.commit_delta();
        frustum.commit();
    }
}

TEST_CASE( "fp3d_occlusion_keeps_bounds_touching_clip_planes",
           "[fp3d][gpu_occlusion]" )
{
    using namespace fp3d_gpu::occlusion;
    const fp3d_gpu_camera_math::matrix4 clip{
        { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 }
    };
    const viewport view{ 128, 96, 1 };
    const auto middle = project( clip, { 0, 0, .5f }, { .25f, .25f, .125f }, view );
    REQUIRE( middle.eligible == 1 );
    CHECK( middle.left == 47 );
    CHECK( middle.right == 80 );
    CHECK( middle.top == 35 );
    CHECK( middle.bottom == 60 );
    CHECK( middle.near_depth == .375f );
    CHECK( project( clip, { 0, 0, .05f }, { .25f, .25f, .125f }, view ).eligible == 0 );
    CHECK( project( clip, { 0, 0, .99f }, { .25f, .25f, .125f }, view ).eligible == 0 );
    CHECK( project( clip, { .9f, 0, .5f }, { .2f, .25f, .125f }, view ).eligible == 0 );
    CHECK( project( clip, { 0, 0, .5f }, { -1, .25f, .125f }, view ).eligible == 0 );
    CHECK( project( clip, { 0, 0, .5f }, { .25f, .25f, .125f }, { 4097, 96, 1 } ).eligible == 0 );
    CHECK( tile_count( 128 ) == 16 );
    CHECK( tile_count( 129 ) == 17 );
}

TEST_CASE( "fp3d_occlusion_leaves_prepass_and_unselected_batches_in_original_order",
           "[fp3d][gpu_occlusion]" )
{
    using namespace fp3d_gpu_world_qa;
    prepared_world world;
    world.width = world.height = 128;
    world.camera.elements = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    auto geometry = std::make_shared<fp3d_geometry::mesh>();
    geometry->vertices.resize( 4 );
    geometry->vertices[0].position = { -.25f, -.25f, .25f };
    geometry->vertices[1].position = { .25f, -.25f, .25f };
    geometry->vertices[2].position = { .25f, .25f, .25f };
    geometry->vertices[3].position = { -.25f, .25f, .25f };
    geometry->indices = { 0, 1, 2, 0, 2, 3, 0, 1, 2, 0, 2, 3 };
    world.resident_geometry = geometry;
    auto instances = std::make_shared<std::vector<fp3d_gpu::mesh_instance>>( 128 );
    ( *instances )[64].offset[2] = .25f;
    world.resident_pages = instances;
    world.batches = { { 0, 12, 0, 1, true, true },
        { 0, 6, 64, 1, true, true }, { 0, 6, 0, 1 }
    };
    world.opaque_batches = 2;
    const auto inputs = prepare_occlusion( world );
    REQUIRE( inputs.candidates.size() == 3 );
    CHECK( inputs.occluders == std::vector<Uint32>{ 0 } );
    CHECK( inputs.candidate_count == 1 );
    CHECK( inputs.candidates[0].eligible == 0 );
    CHECK( inputs.candidates[1].eligible == 1 );
    CHECK( inputs.candidates[1].near_depth == .5f );
    CHECK( inputs.candidates[2].eligible == 0 );
}

TEST_CASE( "fp3d_compute_frustum_preserves_terrain_crossing_clip_planes",
           "[fp3d][terrain_compute]" )
{
    using namespace fp3d_gpu::terrain_compute;
    fp3d_gpu_camera_math::camera camera;
    camera.eye_height = 0;
    camera.horizontal_fov_degrees = 90;
    camera.far_clip = 64;
    const auto projection = fp3d_gpu_camera_math::clip_from_world( camera );
    REQUIRE( projection );
    const auto planes = clip_planes( *projection );
    const vec4 extent{ .5f, .5f, .5f, 0.f };
    CHECK( intersects( planes, { 0.f, 0.f, -3.f, 0.f }, extent ) );
    CHECK( intersects( planes, { 3.5f, 0.f, -3.f, 0.f }, extent ) );
    CHECK( intersects( planes, { 0.f, 0.f, 0.f, 0.f }, extent ) );
    CHECK_FALSE( intersects( planes, { 0.f, 0.f, 1.f, 0.f }, extent ) );
    CHECK_FALSE( intersects( planes, { 8.f, 0.f, -3.f, 0.f }, extent ) );
    CHECK_FALSE( intersects( planes, { 0.f, 0.f, -70.f, 0.f }, extent ) );

    fp3d_geometry::mesh mesh;
    mesh.vertices.resize( 4 );
    mesh.vertices[0].position = { -1.25f, 0.f, 0.f };
    mesh.vertices[1].position = { 1.25f, 0.f, 0.f };
    mesh.vertices[2].position = { 0.f, 3.f, 0.f };
    mesh.vertices[3].position = { 80.f, 80.f, 80.f }; // Not referenced by this model.
    mesh.indices = { 0, 1, 2, 1, 2, 6 };
    const auto bound = make_model( mesh, 0, 3, { 0, 0, 1, 1 }, 0 );
    REQUIRE( bound );
    CHECK( bound->center == vec4{ 0.f, 1.5f, 0.f, 0.f } );
    CHECK( bound->half_extent == vec4{ 1.25f, 1.5f, 0.f, 0.f } );
    CHECK_FALSE( make_model( mesh, 3, 3, {}, 0 ) );
    CHECK_FALSE( make_model( mesh, 6, 3, {}, 0 ) );
    const std::vector<cell> cells{ { { 4, 0, -3 } }, { { 7, 4, -3 } } };
    const auto group = make_block( cells, 0, 2, *bound, 0, 12 );
    REQUIRE( group );
    CHECK( group->center == vec4{ 5.5f, 3.5f, -3.f, 0.f } );
    CHECK( group->half_extent == vec4{ 2.75f, 3.5f, 0.f, 0.f } );
    CHECK( intersects( planes, group->center, group->half_extent ) );
    CHECK_FALSE( make_block( cells, 1, 2, *bound, 0, 12 ) );
}

TEST_CASE( "fp3d_cell_index_matches_snapshot_positions", "[fp3d][cell_index]" )
{
    fp3d_cell_index index;
    std::vector<fp3d_snapshot::cell> tiles( 4 );
    tiles[0].position = tripoint_abs_ms( -8, -1, -1 );
    tiles[1].position = tripoint_abs_ms( 0, 1, 1 );
    tiles[2].position = tripoint_abs_ms( -1, 0, 0 );
    tiles[3].position = tiles[0].position;
    index.rebuild( tiles );
    CHECK( index.get( tiles[0].position ) == &tiles[0] );
    CHECK( index.get( tiles[1].position ) == &tiles[1] );
    CHECK( index.get( tiles[2].position ) == &tiles[2] );
    CHECK( index.get( tripoint_abs_ms( -7, -1, -1 ) ) == nullptr );
    CHECK( index.get( tripoint_abs_ms( -9, -1, -1 ) ) == nullptr );
    CHECK( index.get( tripoint_abs_ms( 0, 2, 1 ) ) == nullptr );
    CHECK( index.get( tripoint_abs_ms( 0, 1, 2 ) ) == nullptr );

    SECTION( "sparse extreme coordinates use bounded storage" ) {
        tiles[1].position = tripoint_abs_ms( std::numeric_limits<int>::max(),
                                           std::numeric_limits<int>::min(), 0 );
        index.rebuild( tiles );
        CHECK( index.get( tiles[0].position ) == &tiles[0] );
        CHECK( index.get( tiles[1].position ) == &tiles[1] );
        CHECK( index.get( tripoint_abs_ms( 0, 1, 1 ) ) == nullptr );
    }
    SECTION( "replacement snapshot removes stale pointers" ) {
        std::vector<fp3d_snapshot::cell> replacement( 1 );
        replacement[0].position = tripoint_abs_ms( 99, 99, 0 );
        index.rebuild( replacement );
        CHECK( index.get( tiles[0].position ) == nullptr );
        CHECK( index.get( replacement[0].position ) == &replacement[0] );
    }
    index.clear();
    CHECK( index.get( tiles[0].position ) == nullptr );
    index.rebuild( {} );
    CHECK( index.get( tiles[1].position ) == nullptr );
}

TEST_CASE( "fp3d_spatial_rebuild_retains_shore_and_chunk_order", "[fp3d][static_floor_cache]" )
{
    using fp3d_gpu_world_qa::terrain_index;
    using shore = terrain_index::shore_cache;
    fp3d_snapshot::scene_snapshot scene;
    scene.geometry_generation = 1;
    const auto add = [&]( const tripoint_abs_ms &p, const char *id ) {
        auto &tile = scene.cells.emplace_back();
        tile.position = p;
        tile.terrain = id;
    };
    const tripoint_abs_ms source( -8, -1, 0 );
    const tripoint_abs_ms across_boundary( -9, -1, 0 );
    const tripoint_abs_ms same_chunk( -7, -1, 0 );
    const tripoint_abs_ms upstairs( -7, -1, 1 );
    add( source, "t_water_dp" );
    add( across_boundary, "t_dirt" );
    add( upstairs, "t_dirt" );
    add( same_chunk, "t_dirt" );
    add( same_chunk, "t_water_dp" ); // The original solid cell owns this position.
    add( tripoint_abs_ms( -8, -1, 1 ), "t_water_dp" );
    scene.cells.back().exterior_only = true;

    terrain_index index;
    const auto mask = [&]( const tripoint_abs_ms &p ) {
        return index.shore.shore_in( shore::block_of( p ) ) & shore::cell_bit( p );
    };
    index.ensure( scene, false );
    CHECK( index.chunks.empty() );
    CHECK( mask( across_boundary ) != 0 );
    index.ensure( scene, true );
    REQUIRE( index.chunks.size() == 3 );
    CHECK( index.chunk_ids == std::vector<size_t>{ 0, 1, 2, 0, 0, 2 } );
    CHECK( index.cells.get( same_chunk ) == &scene.cells[3] );
    CHECK( index.chunks[0].shore & shore::cell_bit( same_chunk ) );
    CHECK( index.chunks[1].shore & shore::cell_bit( across_boundary ) );
    CHECK( index.chunks[2].shore == 0 );
    CHECK( mask( tripoint_abs_ms( -6, -1, 0 ) ) == 0 );
    CHECK( mask( upstairs ) == 0 );

    scene.cells[0].terrain = "t_dirt";
    ++scene.geometry_generation;
    index.ensure( scene, true );
    CHECK( index.chunk_ids == std::vector<size_t>{ 0, 1, 2, 0, 0, 2 } );
    CHECK( index.chunks[0].shore == 0 );
    CHECK( index.chunks[1].shore == 0 );
    CHECK( mask( across_boundary ) == 0 );
}

TEST_CASE( "fp3d_cached_terrain_matches_full_scene_gather", "[fp3d][static_floor_cache]" )
{
    using namespace fp3d_gpu_world_qa;
    fp3d_snapshot::scene_snapshot scene;
    scene.geometry_generation = 1;
    terrain_index cache;
    terrain_index resident( true, true );
    const auto tile = [&]( int x, int y, int z, const std::string &id ) {
        fp3d_snapshot::cell c;
        c.position = tripoint_abs_ms( x, y, z );
        c.terrain = id;
        scene.cells.push_back( c );
    };
    tile( -9, -6, 0, "t_pavement" );
    tile( -8, -6, 0, "t_water_dp" );
    tile( -7, -6, 0, "t_concrete_floor" );
    tile( -7, -6, 1, "t_concrete_floor" );
    tile( -6, -6, 0, "t_grass" );
    tile( -5, -6, 0, "t_floor_metal_gangway" );
    tile( -4, -6, 0, "t_wood_stairs_up_half" );
    tile( -3, -6, 0, "" );
    tile( -2, -6, 0, "t_dirt" );
    scene.cells.back().known = fp3d_snapshot::knowledge::remembered;
    scene.cells.back().ground_connections = 3;
    tile( -8, -8, 0, "t_wall" );
    scene.cells.back().kind = fp3d_snapshot::terrain_kind::wall;
    tile( -8, -8, 1, "t_water_dp" );
    tile( -5, -8, 0, "t_wall" );
    scene.cells.back().kind = fp3d_snapshot::terrain_kind::wall;
    scene.cells.back().known = fp3d_snapshot::knowledge::remembered;
    scene.cells.back().floor_present = false;
    tile( -6, -7, 0, "t_door_glass_c" );
    scene.cells.back().kind = fp3d_snapshot::terrain_kind::glass;
    fp3d_camera::pose view;
    view.eye.x = -5.f;
    view.eye.height = 4.f;
    view.pitch = 27.f;

    const auto compare = [&]( const fp3d_iris::material_id_map *materials = nullptr ) {
        const auto gather = [&]( terrain_index *index ) {
            return prepare( scene, view, false, 512, 512, true, false, false, false,
                            nullptr, nullptr, index, false, nullptr, nullptr, 1.f, materials );
        };
        const auto direct = gather( nullptr );
        const auto cached = gather( &cache );
        const auto split = gather( &resident );
        REQUIRE( direct );
        REQUIRE( cached );
        REQUIRE( split );
        REQUIRE( split->resident_geometry );
        REQUIRE_FALSE( split->instances.empty() );
        REQUIRE( split->resident_instance_count > 0 );
        REQUIRE( split->batches.size() == direct->batches.size() );
        REQUIRE( split->instances.size() + split->resident_instance_count == direct->instances.size() );
        for( size_t i = 0; i < split->batches.size(); ++i ) {
            const auto &draw = split->batches[i];
            const auto &expected = direct->batches[i];
            const auto &mesh = draw.resident ? *split->resident_geometry : split->geometry;
            REQUIRE( draw.index_count == expected.index_count );
            REQUIRE( draw.instance_count == expected.instance_count );
            REQUIRE( draw.iris_terrain_material == expected.iris_terrain_material );
            REQUIRE( draw.iris_terrain_solid == expected.iris_terrain_solid );
            REQUIRE( draw.iris_overhead_occluded == expected.iris_overhead_occluded );
            REQUIRE( draw.shore == expected.shore );
            const auto &stream = draw.paged_instances ? *split->resident_pages :
                                 draw.resident ? split->resident_instances : split->instances;
            const size_t prefix = draw.resident && !draw.paged_instances && split->resident_pages ?
                                  split->resident_pages->size() : 0;
            REQUIRE( draw.first_instance >= prefix );
            const size_t first_instance = draw.first_instance - prefix;
            REQUIRE( first_instance + draw.instance_count <= stream.size() );
            for( Uint32 n = 0; n < draw.instance_count; ++n ) {
                const auto &instance = stream[first_instance + n];
                const auto &expected_instance = direct->instances[expected.first_instance + n];
                auto offset = instance.offset;
                if( draw.resident ) {
                    offset[0] += split->resident_to_scene[0];
                    offset[1] += split->resident_to_scene[1];
                    offset[2] += split->resident_to_scene[2];
                }
                REQUIRE( offset == expected_instance.offset );
                REQUIRE( instance.uv_rect == expected_instance.uv_rect );
                REQUIRE( instance.tint == expected_instance.tint );
            }
            REQUIRE( draw.first_index + draw.index_count <= mesh.indices.size() );
            for( Uint32 n = 0; n < draw.index_count; ++n ) {
                const auto &v = mesh.vertices.at( mesh.indices[draw.first_index + n] );
                const auto &e = direct->geometry.vertices.at( direct->geometry.indices[expected.first_index + n] );
                REQUIRE( v.position == e.position );
                REQUIRE( v.normal == e.normal );
                REQUIRE( v.uv == e.uv );
                REQUIRE( v.color == e.color );
            }
        }
        REQUIRE( direct->floor_count > 0 );
        CHECK( cached->floor_count == direct->floor_count );
        CHECK( cached->wall_count == direct->wall_count );
        CHECK( cached->uncapped_walls == direct->uncapped_walls );
        CHECK( cached->missing == direct->missing );
        CHECK( cached->geometry.indices == direct->geometry.indices );
        REQUIRE( cached->geometry.vertices.size() == direct->geometry.vertices.size() );
        for( size_t i = 0; i < cached->geometry.vertices.size(); ++i ) {
            const auto &v = cached->geometry.vertices[i];
            const auto &expected = direct->geometry.vertices[i];
            REQUIRE( v.position == expected.position );
            REQUIRE( v.normal == expected.normal );
            REQUIRE( v.uv == expected.uv );
            REQUIRE( v.color == expected.color );
        }
        REQUIRE( cached->instances.size() == direct->instances.size() );
        for( size_t i = 0; i < cached->instances.size(); ++i ) {
            REQUIRE( cached->instances[i].offset == direct->instances[i].offset );
            REQUIRE( cached->instances[i].uv_rect == direct->instances[i].uv_rect );
            REQUIRE( cached->instances[i].tint == direct->instances[i].tint );
        }
        REQUIRE( cached->batches.size() == direct->batches.size() );
        for( size_t i = 0; i < cached->batches.size(); ++i ) {
            const auto &a = cached->batches[i];
            const auto &b = direct->batches[i];
            REQUIRE( a.first_index == b.first_index );
            REQUIRE( a.index_count == b.index_count );
            REQUIRE( a.first_instance == b.first_instance );
            REQUIRE( a.instance_count == b.instance_count );
            REQUIRE( a.iris_terrain_material == b.iris_terrain_material );
            REQUIRE( a.iris_terrain_solid == b.iris_terrain_solid );
            REQUIRE( a.iris_overhead_occluded == b.iris_overhead_occluded );
            REQUIRE( a.shore == b.shore );
        }
        REQUIRE( cached->reflective_batches.size() == direct->reflective_batches.size() );
        for( size_t i = 0; i < cached->reflective_batches.size(); ++i ) {
            REQUIRE( cached->reflective_batches[i].material == direct->reflective_batches[i].material );
        }
    };
    compare();
    const fp3d_iris::material_id_map iris_materials( {
        { 101, { "cdda:t_grass" } }, { 102, { "cdda:t_wall" } }
    } );
    compare( &iris_materials );
    const auto iris_world = prepare( scene, view, false, 512, 512, true, false, false, false,
                                     nullptr, nullptr, &resident, false, nullptr, nullptr, 1.f,
                                     &iris_materials );
    REQUIRE( iris_world );
    REQUIRE( iris_world->resident_geometry );
    CHECK( std::all_of( iris_world->batches.begin(), iris_world->batches.end(),
    []( const batch &draw ) { return draw.instance_count > 0; } ) );
    for( int id : { 101, 102 } ) {
        CHECK( std::any_of( iris_world->batches.begin(), iris_world->batches.end(),
        [id]( const batch &draw ) { return draw.resident && draw.iris_terrain_material == id; } ) );
    }
    REQUIRE( cache.plain_cells[0] );
    REQUIRE( cache.plain_cells[9] );
    REQUIRE( cache.plain_cells[11] );
    CHECK_FALSE( cache.plain_cells[5] );
    CHECK_FALSE( cache.plain_cells[6] );
    CHECK_FALSE( cache.plain_cells[7] );
    scene.weather.particles = fp3d_weather::precipitation::rain;
    scene.weather.intensity = .75f;
    view.yaw = -5.f;
    compare();
    compare( &iris_materials );
    scene.cells[1].terrain = "t_dirt";
    scene.cells[0].terrain = "t_grass";
    scene.cells[0].roof_connections = 4;
    scene.cells[3].floor_present = false;
    scene.cells[10].terrain = "t_open_air";
    scene.cells[10].floor_present = false;
    ++scene.geometry_generation;
    cache.invalidate_vehicle_roofs();
    resident.invalidate_vehicle_roofs();
    compare();
    scene.origin = tripoint_abs_ms( -1, -1, 0 );
    view.eye.x += 1.f;
    view.eye.y += 1.f;
    compare();
}
// Opt-in CPU fixture. Both arms reuse the same spatial and model mesh caches.
TEST_CASE( "fp3d_ordinary_terrain_recipe_cpu_profile", "[.][static_terrain_profile]" )
{
    using namespace fp3d_gpu_world_qa;
    using clock = std::chrono::steady_clock;
    fp3d_snapshot::scene_snapshot scene;
    scene.geometry_generation = 1;
    scene.sky.sun_y = .7f;
    scene.sky.sun_z = .7f;
    scene.sky.daylight = .8f;
    scene.cells.reserve( 56000 );
    for( int z = 0; z < 2; ++z ) {
        for( int y = -125; y < 0; ++y ) {
            for( int x = -112; x < 112; ++x ) {
                auto &tile = scene.cells.emplace_back();
                tile.position = tripoint_abs_ms( x, y, z );
                if( ( x + y ) % 3 == 0 ) {
                    tile.kind = kind::wall;
                    tile.terrain = "t_wall";
                } else if( x % 2 == 0 ) {
                    tile.terrain = "t_pavement";
                } else {
                    tile.terrain = "t_concrete_floor";
                    tile.ground_connections = ( x + 112 ) % 8;
                }
            }
        }
    }
    const bool iris = std::getenv( "CATA_IRIS_TERRAIN_PROFILE" ) != nullptr;
    const fp3d_iris::material_id_map iris_materials( {
        { 101, { "cdda:t_wall" } }, { 102, { "cdda:t_pavement" } },
        { 103, { "cdda:t_concrete_floor" } }
    } );
    SDL_Surface_Ptr surface;
    SDL_Renderer_Ptr renderer;
    on_out_of_scope release_tileset( [&] {
        if( iris ) {
            fp3d_materials::release();
        }
    } );
    if( iris ) {
        surface.reset( CreateSurfaceWithFormat( 0, 128, 128, 32, SDL_PIXELFORMAT_RGBA8888 ) );
        REQUIRE( surface );
        renderer.reset( SDL_CreateSoftwareRenderer( surface.get() ) );
        REQUIRE( renderer );
        fp3d_materials::set_tileset( std::make_shared<tileset>(), renderer );
        fp3d_materials::prepare( scene );
        REQUIRE( fp3d_materials::ready() );
    }
    terrain_index cached;
    terrain_index uncached( false );
    terrain_index gpu_resident( true, true );
    fp3d_camera::pose view;
    view.eye.height = 12.f;
    view.pitch = 28.f;
    double cached_ms = 0;
    double uncached_ms = 0;
    double resident_ms = 0;
    std::array<double, 3> spatial_ms{};
    unsigned prepared_tiles = 0;
    const auto sample = [&]( terrain_index &index, double &accumulated, double &spatial,
                             bool warmup ) {
        const auto start = clock::now();
        index.ensure( scene, true );
        const auto indexed = clock::now();
        const auto frame = prepare( scene, view, true, 2424, 1440, true, false, false, true,
                                    nullptr, nullptr, &index, iris, nullptr, nullptr, 1.f,
                                    iris ? &iris_materials : nullptr );
        const auto finish = clock::now();
        REQUIRE( frame );
        REQUIRE( frame->floor_count > 0 );
        REQUIRE( frame->wall_count > 0 );
        prepared_tiles = frame->floor_count + frame->wall_count;
        if( !warmup ) {
            accumulated += std::chrono::duration<double, std::milli>( finish - start ).count();
            spatial += std::chrono::duration<double, std::milli>( indexed - start ).count();
        }
    };
    for( const bool edited : { false, true } ) {
        cached_ms = 0;
        uncached_ms = 0;
        resident_ms = 0;
        spatial_ms.fill( 0 );
        constexpr int samples = 64;
        for( int i = -2; i < samples; ++i ) {
            view.eye.x = i * .25f;
            view.yaw = ( i % 7 ) - 3.f;
            if( edited ) {
                scene.cells[8000].ground_connections = i & 7;
                ++scene.geometry_generation;
            }
            // Rotate the three paths to reduce ordering and warm-cache bias.
            const std::array<terrain_index *, 3> paths{ &cached, &uncached, &gpu_resident };
            const std::array<double *, 3> totals{ &cached_ms, &uncached_ms, &resident_ms };
            for( int offset = 0; offset < 3; ++offset ) {
                const size_t which = ( i + 3 + offset ) % 3;
                sample( *paths[which], *totals[which], spatial_ms[which], i < 0 );
            }
        }
        WARN( "terrain_recipe_cpu_profile iris=" << iris << ", edited=" << edited << ", samples=" << samples
              << ", snapshot_cells=" << scene.cells.size() << ", prepared_tiles=" << prepared_tiles
              << ", cached_ms=" << cached_ms / samples << ", uncached_ms=" << uncached_ms / samples
              << ", resident_ms=" << resident_ms / samples
              << ", cached_spatial_ms=" << spatial_ms[0] / samples
              << ", uncached_spatial_ms=" << spatial_ms[1] / samples
              << ", resident_spatial_ms=" << spatial_ms[2] / samples );
    }
}
TEST_CASE( "fp3d_packed_terrain_dirty_blocks", "[.][static_terrain_profile]" )
{
    using namespace fp3d_gpu_world_qa;
    fp3d_snapshot::scene_snapshot scene;
    scene.geometry_generation = 1;
    scene.sky.sun_y = .7f;
    scene.sky.sun_z = .7f;
    scene.sky.daylight = .8f;
    for( int y = -112; y < 0; ++y ) {
        for( int x = -96; x < 96; ++x ) {
            auto &cell = scene.cells.emplace_back();
            cell.position = tripoint_abs_ms( x, y, 0 );
            cell.terrain = "t_pavement";
        }
    }

    terrain_index resident( true, true );
    fp3d_camera::pose view;
    view.eye.height = 12.f;
    view.pitch = 28.f;
    const auto prepare_frame = [&] {
        auto frame = prepare( scene, view, true, 2424, 1440, true, false, false, true,
                              nullptr, nullptr, &resident );
        REQUIRE( frame );
        REQUIRE( frame->resident_instances.size() > 1000 );
        return std::move( *frame );
    };
    const auto dirty_packed_bytes = []( const prepared_world &before, const prepared_world &after ) {
        const auto *old_bytes = reinterpret_cast<const unsigned char *>(
                                    before.resident_instances.data() );
        const auto *new_bytes = reinterpret_cast<const unsigned char *>(
                                    after.resident_instances.data() );
        const size_t element_size = sizeof( fp3d_gpu::mesh_instance );
        const size_t old_size = before.resident_instances.size() * element_size;
        const size_t new_size = after.resident_instances.size() * element_size;
        const size_t common = std::min( old_size, new_size );
        size_t dirty = new_size - common;
        for( size_t offset = 0; offset < common; offset += 4096 ) {
            const size_t length = std::min<size_t>( 4096, common - offset );
            if( std::memcmp( old_bytes + offset, new_bytes + offset, length ) != 0 ) {
                dirty += length;
            }
        }
        return dirty;
    };

    const auto baseline = prepare_frame();
    CHECK( dirty_packed_bytes( baseline, prepare_frame() ) == 0 );
    // Moving the scene origin alone must preserve encoded terrain at the same world camera.
    scene.origin = tripoint_abs_ms( 1, 0, 0 );
    view.eye.x = -1.f;
    const auto recentered = prepare_frame();
    CHECK( dirty_packed_bytes( baseline, recentered ) == 0 );
    REQUIRE( baseline.resident_instances.size() == recentered.resident_instances.size() );

    // One legitimately changed visible cell edits a single packed instance.
    auto &cell = scene.cells[scene.cells.size() / 2 + 96];
    cell.known = fp3d_snapshot::knowledge::remembered;
    ++scene.geometry_generation;
    const auto visibility = prepare_frame();
    const size_t visibility_dirty = dirty_packed_bytes( recentered, visibility );
    CHECK( visibility_dirty > 0 );
    CHECK( visibility_dirty <= 8192 );

    // Removing that cell shifts all later entries in its tightly packed group.
    cell.floor_present = false;
    ++scene.geometry_generation;
    const auto removed = prepare_frame();
    REQUIRE( removed.resident_instances.size() + 1 == visibility.resident_instances.size() );
    const size_t removed_dirty = dirty_packed_bytes( visibility, removed );
    CHECK( removed_dirty > visibility_dirty );

    view.eye.x += 1.f;
    const auto moved = prepare_frame();
    WARN( "packed_terrain_dirty_blocks packed_bytes=" <<
          baseline.resident_instances.size() * sizeof( fp3d_gpu::mesh_instance ) <<
          ", visibility_dirty=" << visibility_dirty << ", removed_dirty=" << removed_dirty <<
          ", moved_dirty=" << dirty_packed_bytes( removed, moved ) );

    terrain_index split( true, true, true );
    scene.weather.particles = fp3d_weather::precipitation::rain;
    scene.weather.intensity = .75f;
    cell.floor_present = true;
    ++scene.geometry_generation;
    const auto gather = [&]( terrain_index &index ) {
        auto frame = prepare( scene, view, true, 2424, 1440, true, false, false, true,
                              nullptr, nullptr, &index );
        REQUIRE( frame );
        return std::move( *frame );
    };
    const auto instances = []( const prepared_world &frame, const auto &batches ) {
        std::vector<std::array<float, 12>> values;
        for( const auto &draw : batches ) {
            REQUIRE( draw.resident );
            const auto &stream = draw.paged_instances ? *frame.resident_pages : frame.resident_instances;
            const size_t prefix = !draw.paged_instances && frame.resident_pages ?
                                  frame.resident_pages->size() : 0;
            REQUIRE( draw.first_instance >= prefix );
            const size_t first = draw.first_instance - prefix;
            REQUIRE( first + draw.instance_count <= stream.size() );
            for( size_t i = first; i < first + draw.instance_count; ++i ) {
                const auto &item = stream[i];
                auto &value = values.emplace_back();
                std::copy( item.offset.begin(), item.offset.end(), value.begin() );
                std::copy( item.uv_rect.begin(), item.uv_rect.end(), value.begin() + 4 );
                std::copy( item.tint.begin(), item.tint.end(), value.begin() + 8 );
            }
        }
        std::sort( values.begin(), values.end() );
        return values;
    };
    const auto wet_packed = gather( resident );
    const auto wet_split = gather( split );
    REQUIRE( wet_split.resident_pages );
    REQUIRE_FALSE( wet_split.resident_instances.empty() );
    CHECK( wet_split.batches.size() == wet_packed.batches.size() + terrain_index::split_page_budget );
    CHECK( instances( wet_split, wet_split.batches ) == instances( wet_packed, wet_packed.batches ) );
    REQUIRE_FALSE( wet_packed.reflective_batches.empty() );
    size_t reflected = 0;
    for( const auto &reflection : wet_split.reflective_batches ) {
        CHECK( reflection.material == wet_packed.reflective_batches.front().material );
        reflected += reflection.draws.instance_count;
    }
    CHECK( reflected == wet_packed.reflective_batches.front().draws.instance_count );
    const auto repeated = gather( split );
    CHECK( repeated.resident_page_revision == wet_split.resident_page_revision );
    const auto selected = std::find_if( wet_split.batches.begin(), wet_split.batches.end(),
    []( const batch &draw ) {
        return draw.paged_instances && draw.instance_count == terrain_index::instance_pages::page_size;
    } );
    REQUIRE( selected != wet_split.batches.end() );
    const auto &offset = ( *wet_split.resident_pages )[selected->first_instance].offset;
    const auto coordinate = scene.origin + tripoint_rel_ms(
                                static_cast<int>( offset[0] + wet_split.resident_to_scene[0] ),
                                static_cast<int>( offset[2] + wet_split.resident_to_scene[2] ), 0 );
    const auto edited_cell = std::find_if( scene.cells.begin(), scene.cells.end(), [&]( const auto &entry ) {
        return entry.position == coordinate;
    } );
    REQUIRE( edited_cell != scene.cells.end() );
    edited_cell->floor_present = false;
    ++scene.geometry_generation;
    const auto edited_packed = gather( resident );
    const auto edited_split = gather( split );
    CHECK( instances( edited_split, edited_split.batches ) == instances( edited_packed,
            edited_packed.batches ) );
    REQUIRE( edited_split.resident_pages );
    REQUIRE( edited_split.resident_pages->size() == wet_split.resident_pages->size() );
    constexpr size_t page_size = terrain_index::instance_pages::page_size;
    constexpr size_t page_bytes = sizeof( fp3d_gpu::mesh_instance ) * page_size;
    size_t dirty_pages = 0;
    for( size_t i = 0; i < wet_split.resident_pages->size(); i += page_size ) {
        if( std::memcmp( wet_split.resident_pages->data() + i,
                         edited_split.resident_pages->data() + i, page_bytes ) != 0 ) {
            ++dirty_pages;
        }
    }
    CHECK( dirty_pages == 1 );
    CHECK( dirty_packed_bytes( wet_split, edited_split ) == 0 );
    const size_t packed_edit = dirty_packed_bytes( wet_packed, edited_packed );
    CHECK( packed_edit > page_bytes );
    WARN( "terrain_page_split packed_edit=" << packed_edit << ", split_edit=" <<
          dirty_pages * page_bytes << ", extra_batches=" <<
          wet_split.batches.size() - wet_packed.batches.size() );
}

TEST_CASE( "fp3d_split_terrain_pages_keep_packed_offsets_when_new_blocks_appear",
           "[fp3d][resident_instance_pages]" )
{
    using namespace fp3d_gpu_world_qa;
    fp3d_snapshot::scene_snapshot scene;
    scene.geometry_generation = 1;
    const auto tile = [&]( const tripoint_abs_ms &position, const char *terrain ) {
        auto &cell = scene.cells.emplace_back();
        cell.position = position;
        cell.terrain = terrain;
    };
    tile( tripoint_abs_ms( 0, -7, 0 ), "t_pavement" );
    tile( tripoint_abs_ms( 1, -7, 0 ), "t_water_dp" );
    terrain_index cache( true, true, true );
    const fp3d_iris::material_id_map materials( { { 101, { "cdda:t_pavement" } },
                                                 { 102, { "cdda:t_floor" } } } );
    const fp3d_camera::pose view{ 0.f, 22.f, { 0.f, 4.f, 1.f } };
    const auto gather = [&] {
        return prepare( scene, view, false, 512, 512, true, false, false, false, nullptr,
                        nullptr, &cache, false, nullptr, nullptr, 1.f, &materials );
    };
    const auto water_index = []( const prepared_world &frame ) {
        for( const auto &entry : frame.reflective_batches ) {
            if( is_water( entry.surface ) && entry.draws.resident ) {
                return entry.draws.first_instance;
            }
        }
        return SDL_MAX_UINT32;
    };
    const auto first = gather();
    REQUIRE( first );
    REQUIRE( first->resident_pages );
    REQUIRE( water_index( *first ) != SDL_MAX_UINT32 );
    tile( tripoint_abs_ms( 0, -15, 0 ), "t_floor" );
    ++scene.geometry_generation;
    const auto next = gather();
    REQUIRE( next );
    REQUIRE( next->resident_pages );
    CHECK( next->resident_page_revision != first->resident_page_revision );
    CHECK( next->resident_pages->size() == first->resident_pages->size() );
    CHECK( water_index( *next ) == water_index( *first ) );
    REQUIRE( next->resident_instances.size() == first->resident_instances.size() );
    CHECK( std::memcmp( next->resident_instances.data(), first->resident_instances.data(),
                        first->resident_instances.size() * sizeof( fp3d_gpu::mesh_instance ) ) == 0 );
}

TEST_CASE( "fp3d_static_instance_upload_positions_survive_movement_within_anchor",
           "[fp3d][resident_instance_anchor]" )
{
    using namespace fp3d_gpu_world_qa;
    fp3d_snapshot::scene_snapshot scene;
    terrain_index storage( true, true );
    scene.geometry_generation = 1;
    scene.origin = tripoint_abs_ms( -64, 64, 0 );
    auto &cell = scene.cells.emplace_back();
    cell.position = tripoint_abs_ms( -63, 58, 0 );
    cell.terrain = "t_pavement";
    fp3d_camera::pose view;
    view.eye.height = 3.f;
    view.pitch = 25.f;
    const auto prepare_static = [&]() {
        return prepare( scene, view, false, 512, 512, true, false, false, false,
                        nullptr, nullptr, &storage );
    };
    const auto first = prepare_static();
    REQUIRE( first );
    REQUIRE( first->batches.size() == 1 );
    REQUIRE( first->batches.front().resident );
    REQUIRE( first->resident_instance_count == 1 );
    REQUIRE( first->resident_pages );
    CHECK( first->resident_pages->size() == 64 );
    CHECK( first->resident_instances.empty() );
    REQUIRE( first->batches.front().paged_instances );
    const auto first_slot = first->batches.front().first_instance;
    REQUIRE( first->instances.empty() );
    const auto compute = prepare_terrain_compute( *first );
    REQUIRE( compute.draw_indices == std::vector<Uint32>{ 0 } );
    REQUIRE( compute.cells.size() == 1 );
    REQUIRE( compute.models.size() == 1 );
    REQUIRE( compute.blocks.size() == 1 );
    const auto &cached = ( *first->resident_pages )[first_slot];
    CHECK( compute.cells.front().position == std::array<float, 3>{ cached.offset[0], cached.offset[1],
                                                                   cached.offset[2] } );
    CHECK( compute.cells.front().tint == cached.tint );
    CHECK( compute.models.front().uv_rect == cached.uv_rect );
    CHECK( compute.blocks.front().revision == first->material_revision );
    auto translated = *first;
    translated.camera.elements = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    const auto translated_planes = terrain_compute_planes( translated );
    CHECK( translated_planes[0][3] == 1.f + translated.resident_to_scene[0] );
    auto invalid = *first;
    invalid.batches.front().instance_count = 2;
    const auto altered = std::make_shared<std::vector<fp3d_gpu::mesh_instance>>( *first->resident_pages );
    ( *altered )[first_slot + 1] = cached;
    ( *altered )[first_slot + 1].uv_rect[0] += .125f;
    invalid.resident_pages = altered;
    CHECK( prepare_terrain_compute( invalid ).blocks.empty() );
    terrain_compute_input_cache compute_cache;
    CHECK_FALSE( compute_cache.reuse_or_rebuild( *first ) );
    CHECK( compute_cache.reuse_or_rebuild( translated ) );
    const auto *cells_data = compute_cache.inputs().cells.data();
    scene.origin = tripoint_abs_ms( -62, 65, 0 );
    view.eye.x -= 2.f;
    view.eye.y -= 1.f;
    const auto second = prepare_static();
    REQUIRE( second );
    REQUIRE( second->resident_instance_count == 1 );
    REQUIRE( second->batches.front().first_instance == first_slot );
    CHECK( first->resident_pages == second->resident_pages );
    REQUIRE( first->resident_page_revision );
    CHECK( first->resident_page_revision == second->resident_page_revision );
    CHECK( compute_cache.reuse_or_rebuild( *second ) );
    CHECK( compute_cache.inputs().cells.data() == cells_data );
    CHECK( first->resident_geometry == second->resident_geometry );
    CHECK( second->resident_to_scene[0] == first->resident_to_scene[0] - 2.f );
    CHECK( second->resident_to_scene[2] == first->resident_to_scene[2] - 1.f );

    const float floor_height = fp3d_camera::floor_height;
    for( const int z : { 1, -1, 7, 0 } ) {
        // Keep the absolute camera position fixed. Only its scene origin changes.
        scene.origin = tripoint_abs_ms( -62, 65, z );
        const float eye_height = view.eye.height;
        view.eye.height -= z * floor_height;
        const auto changed_floor = prepare_static();
        view.eye.height = eye_height;
        REQUIRE( changed_floor );
        REQUIRE( changed_floor->batches.size() == 1 );
        CHECK( changed_floor->batches.front().first_instance == first_slot );
        REQUIRE( changed_floor->resident_pages == first->resident_pages );
        CHECK( changed_floor->resident_page_revision == first->resident_page_revision );
        CHECK( changed_floor->resident_geometry == first->resident_geometry );
        CHECK( changed_floor->resident_to_scene[1] == Approx( -z * floor_height ) );
        CHECK( iris_light_cell( cached.offset, changed_floor->resident_to_scene, scene.origin ) ==
               cell.position );
        CHECK( compute_cache.reuse_or_rebuild( *changed_floor ) );
        CHECK( compute_cache.inputs().cells.data() == cells_data );
        auto shifted_camera = *changed_floor;
        shifted_camera.camera.elements = translated.camera.elements;
        CHECK( terrain_compute_planes( shifted_camera )[2][3] ==
               Approx( 1.f + shifted_camera.resident_to_scene[1] ) );
    }

    scene.origin = tripoint_abs_ms( 0, 65, 0 );
    view.eye.x -= 62.f;
    const auto crossed = prepare_static();
    REQUIRE( crossed );
    REQUIRE( crossed->resident_instance_count == 1 );
    REQUIRE( crossed->batches.front().first_instance == first_slot );
    CHECK( crossed->resident_to_scene[0] == 0.f );
    REQUIRE( crossed->resident_pages );
    CHECK( crossed->resident_pages != first->resident_pages );
    CHECK( crossed->resident_page_revision != first->resident_page_revision );
    CHECK_FALSE( compute_cache.reuse_or_rebuild( *crossed ) );
    REQUIRE( compute_cache.inputs().cells.size() == 1 );
    CHECK( compute_cache.inputs().cells.front().position[0] == -63.f );
    CHECK( ( *crossed->resident_pages )[first_slot].offset[0] == -63.f );
    CHECK( ( *first->resident_pages )[first_slot].offset[0] == 65.f );
    CHECK( crossed->resident_geometry == first->resident_geometry );

    auto rerouted = *crossed;
    rerouted.batches.front().paged_instances = false;
    CHECK_FALSE( compute_cache.reuse_or_rebuild( rerouted ) );
    CHECK( compute_cache.inputs().blocks.empty() );
    CHECK( compute_cache.reuse_or_rebuild( rerouted ) );
    ++rerouted.material_revision;
    CHECK_FALSE( compute_cache.reuse_or_rebuild( rerouted ) );
}
TEST_CASE( "fp3d_resident_mesh_palette_keeps_offsets_and_caps_storage", "[fp3d][resident_model_cache]" )
{
    fp3d_geometry::resident_model_meshes<int> palette;
    const auto triangle = []( fp3d_geometry::mesh &mesh ) {
        mesh.vertices.resize( 3 );
        mesh.indices = { 0, 1, 2 };
    };
    const auto first = palette.retain( 0, triangle );
    REQUIRE( first );
    const auto original = palette.geometry();
    REQUIRE( palette.retain( 0, triangle )->first == first->first );
    REQUIRE( original == palette.geometry() );
    for( int i = 1; i < 512; ++i ) {
        const auto next = palette.retain( i, triangle );
        REQUIRE( next );
        REQUIRE( next->first == static_cast<unsigned>( i * 3 ) );
    }
    CHECK_FALSE( palette.retain( 512, triangle ) );
    REQUIRE( palette.geometry()->indices.size() == 512 * 3 );
    REQUIRE( original->indices.size() == 3 );
    palette.set_atlas_layout( 1, 4 );
    CHECK_FALSE( palette.geometry() );
    auto too_big = []( fp3d_geometry::mesh &mesh ) {
        mesh.vertices.resize( ( 4 * 1024 * 1024 ) / sizeof( fp3d_geometry::vertex ) + 1 );
        mesh.indices = { 0, 1, 2 };
    };
    CHECK_FALSE( palette.retain( 0, too_big ) );
    CHECK_FALSE( palette.geometry() );
    CHECK( palette.retain( 0, triangle )->first == 0 );
}
TEST_CASE( "fp3d_resident_terrain_stream_uses_absolute_storey_height",
           "[fp3d][resident_instance_pages]" )
{
    using namespace fp3d_gpu_world_qa;
    constexpr float floor_height = fp3d_camera::floor_height;
    fp3d_snapshot::scene_snapshot scene;
    scene.geometry_generation = 1;
    scene.origin = tripoint_abs_ms( 0, 0, 3 );
    for( int z : { 7, 8 } ) {
        for( int y = -24; y <= -16; ++y ) {
            for( int x = -4; x <= 4; ++x ) {
                auto &floor = scene.cells.emplace_back();
                floor.terrain = "t_pavement";
                floor.position = tripoint_abs_ms( x, y, z );
            }
        }
    }
    terrain_index index( true, true );
    fp3d_camera::pose view;
    view.eye.height = 4.f * floor_height + 1.65f;
    const fp3d_iris::material_id_map iris( { { 101, { "cdda:t_pavement" } } } );
    const auto prepare_world = [&] {
        return prepare( scene, view, false, 512, 512, true, false, false, false,
                        nullptr, nullptr, &index, false, nullptr, nullptr, 1.f, &iris );
    };
    const auto first = prepare_world();
    REQUIRE( first );
    REQUIRE( first->resident_instances.size() == scene.cells.size() );
    CHECK_FALSE( first->resident_pages );
    for( const int z : { 4, 6, 7, 3 } ) {
        scene.origin = tripoint_abs_ms( 0, 0, z );
        // Compare identical world geometry at the same absolute view.
        view.eye.height = ( 7 - z ) * floor_height + 1.65f;
        const auto next = prepare_world();
        REQUIRE( next );
        CHECK( next->resident_geometry == first->resident_geometry );
        REQUIRE( next->resident_instances.size() == first->resident_instances.size() );
        CHECK( std::memcmp( next->resident_instances.data(), first->resident_instances.data(),
                            first->resident_instances.size() * sizeof( fp3d_gpu::mesh_instance ) ) == 0 );
        for( const auto &instance : next->resident_instances ) {
            const int floor = iris_light_cell( instance.offset, next->resident_to_scene, scene.origin ).z();
            REQUIRE( ( floor == 7 || floor == 8 ) );
        }
    }
}

TEST_CASE( "fp3d_block_instance_pages_retain_offsets_and_evict_inactive_blocks",
           "[fp3d][resident_instance_pages]" )
{
    using pages_type = fp3d_gpu::instance_pages<int, int>;
    pages_type pages;
    const auto encode = []( int x ) { return x + 64; };
    pages.begin_frame();
    const auto first = pages.write( 1, { 3, 5 }, encode );
    const auto neighbour = pages.write( 2, { 7 }, encode );
    REQUIRE( first == 0 );
    REQUIRE( neighbour == pages_type::page_size );
    REQUIRE( pages.data()[*first + 1] == 69 );
    REQUIRE( pages.data()[*neighbour] == 71 );
    const auto revision = pages.snapshot_revision();
    const auto *storage = pages.data().data();
    CHECK( pages.write( 1, { 3, 4 }, encode ) == first );
    CHECK( pages.data().data() == storage );
    CHECK( pages.snapshot_revision() != revision );
    CHECK( pages.write( 1, { 3, 5 }, encode ) == first );
    const auto previous = pages.snapshot();
    const auto previous_revision = pages.snapshot_revision();

    pages.begin_frame();
    CHECK( pages.write( 2, { 7 }, encode ) == neighbour );
    CHECK( pages.snapshot() == previous );
    CHECK( pages.snapshot_revision() == previous_revision );
    CHECK( pages.write( 1, { 3, 6 }, encode ) == first );
    CHECK( pages.data()[*first + 1] == 70 );
    CHECK( pages.snapshot_revision() != previous_revision );
    CHECK( ( *previous )[*first + 1] == 69 );
    CHECK( pages.data()[*neighbour] == 71 );
    for( int frame = 0; frame < 33; ++frame ) {
        pages.begin_frame();
        REQUIRE( pages.write( 2, { 7 }, encode ) == neighbour );
    }
    CHECK( pages.write( 3, { 13 }, encode ) == first );
    CHECK( pages.data()[*first] == 77 );
    CHECK( pages.data()[*neighbour] == 71 );
    for( size_t i = 2; i < pages_type::page_count; ++i ) {
        REQUIRE( pages.write( static_cast<int>( i + 100 ), { 9 }, encode ) );
    }
    CHECK( pages.data().size() == pages_type::max_extent );
    CHECK_FALSE( pages.write( 10000, { 9 }, encode ) );
    CHECK_FALSE( pages.write( 2, std::vector<int>( pages_type::page_size + 1 ), encode ) );
    CHECK( pages.write( 2, { 7 }, encode ) == neighbour );
    pages.clear();
    CHECK( pages.data().empty() );
    CHECK( pages.write( 2, { 7 }, encode ) == first );
}

TEST_CASE( "fp3d_open_structure_reuses_resident_mesh_with_sorted_alpha_and_shadows",
           "[fp3d][overhead][open_structure]" )
{
    using namespace fp3d_gpu_world_qa;
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 0, 0, 0 );
    scene.geometry_generation = 1;
    for( int z = 0; z <= 2; ++z ) {
        auto &tile = scene.cells.emplace_back();
        tile.position = tripoint_abs_ms( 0, 0, z );
        tile.terrain = z ? "t_flat_roof" : "t_pavement";
        tile.open_structure_above = z > 0;
    }
    terrain_index cache( true, true, true );
    const auto view = fp3d_camera::orbit_pose( {}, 0, 0 );
    const auto frame = [&]( float opacity ) {
        return prepare( scene, view, true, 512, 512, true, false, false, true, nullptr,
                        nullptr, &cache, true, nullptr, nullptr, opacity );
    };
    const auto far = frame( 1.f );
    const auto middle = frame( .55f );
    const auto near = frame( .1f );
    REQUIRE( far );
    REQUIRE( middle );
    REQUIRE( near );
    REQUIRE( far->resident_geometry );
    CHECK( far->resident_geometry == middle->resident_geometry );
    CHECK( far->resident_geometry == near->resident_geometry );
    CHECK( far->opaque_batches > near->opaque_batches );
    CHECK( far->shadow_only_batches.empty() );
    REQUIRE( near->badge_end + 2 == near->blend_end );
    const auto alpha = []( const prepared_world &world, const batch &draw ) {
        REQUIRE( draw.resident );
        const size_t prefix = world.resident_pages ? world.resident_pages->size() : 0;
        return world.resident_instances.at( draw.first_instance - prefix ).tint[3];
    };
    CHECK( alpha( *middle, middle->batches.at( middle->badge_end ) ) == Approx( .55f ) );
    CHECK( alpha( *near, near->batches.at( near->badge_end ) ) == Approx( .1f ) );
    CHECK( alpha( *near, near->batches.at( near->badge_end + 1 ) ) == Approx( .1f ) );
    CHECK( near->shadow_only_batches.size() == 1 );
    CHECK( near->batches.at( near->badge_end ).first_instance <
           near->batches.at( near->badge_end + 1 ).first_instance );
}

TEST_CASE( "fp3d_overhead_open_structure_fades_vehicle_body_and_glass_together",
           "[fp3d][overhead][open_structure][vehicle]" )
{
    using namespace fp3d_gpu_world_qa;
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 64, 64, 2 );
    auto &platform = scene.cells.emplace_back();
    platform.position = scene.origin + tripoint_rel_ms::above;
    platform.terrain = "t_flat_roof";
    platform.open_structure_above = true;
    const auto add_vehicle = [&]( const tripoint_rel_ms &origin, int mount_x ) {
        auto &vehicle = scene.vehicles.emplace_back();
        vehicle.origin = scene.origin + origin;
        for( const auto &id : { "controls", "windshield" } ) {
            auto &part = vehicle.parts.emplace_back();
            part.id = id;
            part.kind = part.id == "windshield" ? fp3d_vehicle::role::window : fp3d_vehicle::role::other;
            part.mount_x = mount_x;
            part.native_position = vehicle.origin + tripoint_rel_ms( mount_x, 0, 0 );
        }
    };
    add_vehicle( tripoint_rel_ms( -4, 0, 0 ), 0 );
    // Vehicle origin is just outside the platform. Its mounted parts are on it.
    add_vehicle( tripoint_rel_ms( 1, 0, 1 ), -1 );
    add_vehicle( tripoint_rel_ms( 4, 0, 1 ), 0 );
    const auto view = fp3d_camera::orbit_pose( {}, 0, 0 );
    const auto frame = [&]( float opacity, bool overhead = true ) {
        return prepare( scene, view, overhead, 512, 512, true, false, false, false,
                        nullptr, nullptr, nullptr, false, nullptr, nullptr, opacity );
    };
    const auto near = frame( .1f );
    const auto far = frame( 1.f );
    const auto first_person = frame( .1f, false );
    REQUIRE( near );
    REQUIRE( far );
    REQUIRE( first_person );
    REQUIRE( near->vehicle_pane_count == 3 );
    CHECK( near->geometry.indices == far->geometry.indices );
    const auto check_vehicles = [&]( const prepared_world &world, float opacity ) {
        unsigned opaque_bodies = 0;
        unsigned faded_bodies = 0;
        unsigned windows = 0;
        for( Uint32 i = 0; i < world.blend_end; ++i ) {
            const auto &draw = world.batches[i];
            if( draw.resident ) {
                continue;
            }
            const auto &instance = world.instances.at( draw.first_instance );
            const bool window = i >= world.badge_end && draw.shadow_caster == iris_caster::entity;
            const bool faded_body = i >= world.badge_end &&
                                    std::any_of( world.shadow_only_batches.begin(), world.shadow_only_batches.end(),
            [&]( const batch &shadow ) {
                return shadow.shadow_caster == iris_caster::entity &&
                       shadow.first_index == draw.first_index && shadow.index_count == draw.index_count;
            } );
            if( window || faded_body ) {
                const auto &vertex = world.geometry.vertices.at( world.geometry.indices.at( draw.first_index ) );
                const bool on_platform = std::abs( vertex.position[0] ) < 2.f;
                CHECK( instance.tint[3] == Approx( on_platform ? opacity : 1.f ) );
                windows += window ? draw.index_count / 6 : 0;
                faded_bodies += faded_body;
            } else if( i < world.opaque_batches && draw.shadow_caster == iris_caster::entity ) {
                CHECK( instance.tint[3] == 1.f );
                ++opaque_bodies;
            }
        }
        CHECK( windows == 3 );
        REQUIRE( opaque_bodies > 0 );
        if( opacity < 1.f ) {
            REQUIRE( faded_bodies > 0 );
            const auto vehicle_shadows = std::count_if( world.shadow_only_batches.begin(),
            world.shadow_only_batches.end(), []( const batch &draw ) {
                return draw.shadow_caster == iris_caster::entity;
            } );
            CHECK( vehicle_shadows == faded_bodies );
        } else {
            CHECK( faded_bodies == 0 );
        }
    };
    check_vehicles( *near, .1f );
    check_vehicles( *far, 1.f );
    check_vehicles( *first_person, 1.f );
}

TEST_CASE( "fp3d_overhead_same_storey_vehicle_roof_fades_independently", "[fp3d][actor_roof][vehicle]" )
{
    using namespace fp3d_gpu_world_qa;
    using fp3d_vehicle::role;
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 64, 64, 0 );
    auto &vehicle = scene.vehicles.emplace_back();
    vehicle.origin = scene.origin;
    const auto add = [&]( role kind, const char *id, int x ) {
        auto &part = vehicle.parts.emplace_back();
        part.kind = kind;
        part.id = id;
        part.mount_x = x;
        part.native_position = scene.origin + tripoint_rel_ms( x, 0, 0 );
    };
    add( role::frame, "frame", 0 );
    add( role::roof, "roof", 0 );
    add( role::seat, "seat", 0 );
    add( role::frame, "frame", 2 );
    const auto view = fp3d_camera::orbit_pose( {}, 0, 0 );
    const auto frame = [&]( float opacity, bool overhead ) {
        return prepare( scene, view, overhead, 512, 512, true, false, false, false,
                        nullptr, nullptr, nullptr, false, nullptr, nullptr, opacity );
    };
    const auto far = frame( 1.f, true );
    const auto near = frame( fp3d_camera::open_structure_opacity( fp3d_camera::orbit_min_distance ), true );
    const auto middle = frame( .55f, true );
    const auto first = frame( .1f, false );
    REQUIRE( far );
    REQUIRE( near );
    REQUIRE( middle );
    REQUIRE( first );
    unsigned roofs = 0;
    unsigned body = 0;
    for( const auto &draw : far->batches ) {
        if( draw.shadow_caster != iris_caster::entity ) { continue; }
        const auto same_range = [&]( const batch &entry ) {
            return entry.first_index == draw.first_index && entry.index_count == draw.index_count;
        };
        const auto close = std::find_if( near->batches.begin(), near->batches.end(), same_range );
        const auto mid = std::find_if( middle->batches.begin(), middle->batches.end(), same_range );
        REQUIRE( mid != middle->batches.end() );
        if( draw.actor_roof_occluder ) {
            ++roofs;
            CHECK( close == near->batches.end() );
            CHECK( middle->instances.at( mid->first_instance ).tint[3] == Approx( .5f ) );
            CHECK_FALSE( mid->actor_roof_occluder );
            CHECK( std::any_of( near->shadow_only_batches.begin(), near->shadow_only_batches.end(), same_range ) );
            CHECK( far->instances.at( draw.first_instance ).tint[3] == 1.f );
        } else {
            ++body;
            REQUIRE( close != near->batches.end() );
            CHECK( near->instances.at( close->first_instance ).tint[3] == 1.f );
            CHECK( middle->instances.at( mid->first_instance ).tint[3] == 1.f );
        }
    }
    CHECK( roofs > 0 );
    CHECK( body > 0 );
    CHECK( std::any_of( first->batches.begin(), first->batches.end(), []( const batch &draw ) {
        return draw.actor_roof_occluder;
    } ) );
}

TEST_CASE( "fp3d_overhead_faded_vehicle_roof_does_not_intercept_picking", "[fp3d][actor_roof][targeting]" )
{
    using fp3d_vehicle::role;
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 64, 64, 0 );
    auto &ground = scene.cells.emplace_back();
    ground.position = scene.origin;
    ground.terrain = "t_pavement";
    auto &car = scene.vehicles.emplace_back();
    car.origin = scene.origin;
    for( const auto kind : { role::frame, role::seat, role::roof } ) {
        auto &part = car.parts.emplace_back();
        part.index = static_cast<int>( car.parts.size() ) - 1;
        part.kind = kind;
        part.native_position = scene.origin;
        part.id = kind == role::roof ? "roof" : kind == role::seat ? "seat" : "frame";
    }
    const fp3d_camera::offset eye{ 0, 0, 10 };
    const auto pick = [&]( float opacity, bool overhead ) {
        return fp3d_targeting::ray( scene, 0, 90, eye, 20, 0, 0, 1,
                                    overhead, overhead, opacity );
    };
    const auto far = pick( 1.f, true );
    const auto middle = pick( .55f, true );
    const auto near = pick( .1f, true );
    const auto first_person = pick( .1f, false );
    REQUIRE( far );
    REQUIRE( middle );
    REQUIRE( near );
    REQUIRE( first_person );
    CHECK( far->id == "roof" );
    CHECK( first_person->id == "roof" );
    CHECK( middle->id == "seat" );
    CHECK( near->id == "seat" );
    CHECK( near->vehicle_part == 1 );
    CHECK( near->position == scene.origin );
    const auto interior = fp3d_targeting::cutaway_tile_target( scene, scene.origin );
    REQUIRE( interior );
    CHECK( interior->id == "seat" );
    CHECK( interior->vehicle_part == 1 );
    CHECK_FALSE( fp3d_targeting::cutaway_tile_target( scene,
                 scene.origin + tripoint_rel_ms::above ) );
    ground.exterior_only = true;
    CHECK_FALSE( fp3d_targeting::cutaway_tile_target( scene, scene.origin ) );
    ground.exterior_only = false;
    car.parts.erase( car.parts.begin() + 1 );
    const auto frame = pick( .1f, true );
    REQUIRE( frame );
    CHECK( frame->id == "frame" );
    car.parts.erase( car.parts.begin() );
    const auto roof_only = fp3d_targeting::cutaway_tile_target( scene, scene.origin );
    REQUIRE( roof_only );
    CHECK( roof_only->type == fp3d_targeting::kind::terrain );
    auto &npc = scene.sprites.emplace_back();
    npc.position = scene.origin;
    npc.kind = fp3d_snapshot::sprite_kind::character;
    npc.id = "npc_male";
    const auto actor = fp3d_targeting::cutaway_tile_target( scene, scene.origin );
    REQUIRE( actor );
    CHECK( actor->type == fp3d_targeting::kind::creature );
}

TEST_CASE( "fp3d_overhead_open_contents_fade_and_pointer_stays_on_avatar_storey",
           "[fp3d][overhead][open_structure]" )
{
    using namespace fp3d_gpu_world_qa;
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 0, 0, 4 );
    for( int z = 4; z <= 5; ++z ) {
        auto &tile = scene.cells.emplace_back();
        tile.position = tripoint_abs_ms( 0, 0, z );
        tile.terrain = "t_floor";
        tile.furniture = fp3d_furniture::describe( "f_table" );
        REQUIRE( tile.furniture );
        tile.open_structure_above = z > 4;
        auto &item = scene.sprites.emplace_back();
        item.position = tile.position;
        item.kind = fp3d_snapshot::sprite_kind::item;
        item.id = "rock";
        item.height = .5f;
        item.elevation = 1.25f;
    }
    const fp3d_camera::offset eye{ 0.f, 0.f, 12.f };
    const auto unrestricted = fp3d_targeting::ray( scene, 0, 89, eye, 20, 0, 0, 1, true );
    const auto pointer = fp3d_targeting::ray( scene, 0, 89, eye, 20, 0, 0, 1, true, true );
    REQUIRE( unrestricted );
    REQUIRE( pointer );
    CHECK( unrestricted->position == scene.cells.back().position );
    CHECK( pointer->position == scene.origin );
    CHECK( pointer->type != fp3d_targeting::kind::terrain );

    const auto view = fp3d_camera::orbit_pose( {}, 0, 0 );
    const auto near = prepare( scene, view, true, 512, 512, true, false, false, false, nullptr,
                               nullptr, nullptr, false, nullptr, nullptr, .1f );
    const auto far = prepare( scene, view, true, 512, 512, true );
    REQUIRE( near );
    REQUIRE( far );
    const auto has_draw = []( const prepared_world &world, Uint32 begin, Uint32 end,
    float height, float opacity, bool furniture ) {
        for( Uint32 i = begin; i < end; ++i ) {
            const auto &draw = world.batches[i];
            for( Uint32 n = 0; n < draw.instance_count; ++n ) {
                const auto &instance = world.instances.at( draw.first_instance + n );
                if( instance.offset[1] == Approx( height ) && instance.tint[3] == Approx( opacity ) &&
                    ( draw.index_count > 6 ) == furniture ) {
                    return true;
                }
            }
        }
        return false;
    };
    const float upper = fp3d_camera::floor_height;
    CHECK( has_draw( *near, near->badge_end, near->blend_end, upper, .1f, true ) );
    CHECK( has_draw( *near, near->badge_end, near->blend_end, upper + 1.25f, .1f, false ) );
    CHECK( has_draw( *near, 0, near->opaque_batches, 0.f, 1.f, true ) );
    CHECK( has_draw( *near, 0, near->opaque_batches, 1.25f, 1.f, false ) );
    CHECK( has_draw( *far, 0, far->opaque_batches, upper, 1.f, true ) );
    CHECK( has_draw( *far, 0, far->opaque_batches, upper + 1.25f, 1.f, false ) );
}

TEST_CASE( "fp3d_pointer_cutaway_lowers_only_near_walls_in_cached_and_direct_geometry",
           "[fp3d][cutaway][static_floor_cache]" )
{
    using namespace fp3d_gpu_world_qa;
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 0, 0, 4 );
    scene.geometry_generation = 1;
    scene.pointer_room.emplace();
    scene.pointer_room->anchor = scene.origin;
    scene.pointer_room->interior.insert( scene.origin );
    for( const int x : { -1, 1 } ) {
        auto &tile = scene.cells.emplace_back();
        tile.position = tripoint_abs_ms( x, 0, 4 );
        tile.terrain = "t_wall";
        tile.kind = kind::wall;
        tile.over_avatar_region = true;
        scene.pointer_room->columns.insert( tile.position );
    }
    terrain_index cache;
    const auto wall_height = [&]( const prepared_world &frame, int x, bool shadow = false ) {
        float height = 0;
        for( const auto &draw : shadow ? frame.shadow_only_batches : frame.batches ) {
            for( unsigned n = 0; n < draw.instance_count; ++n ) {
                const auto &instance = frame.instances[draw.first_instance + n];
                if( instance.offset[0] != x ) { continue; }
                for( unsigned i = 0; i < draw.index_count; ++i ) {
                    const auto vertex = frame.geometry.indices[draw.first_index + i];
                    height = std::max( height, frame.geometry.vertices[vertex].position[1] +
                                       instance.offset[1] );
                }
            }
        }
        return height;
    };
    for( const int camera_side : { -1, 1 } ) {
        const auto view = fp3d_camera::orbit_pose(
                          { camera_side < 0 ? 90.f : 270.f, 60.f, 18.f }, 0, 0 );
        for( const bool cached : { false, true } ) {
            const auto frame = prepare( scene, view, true, 800, 600, true,
                                        false, false, false, nullptr, nullptr, cached ? &cache : nullptr );
            REQUIRE( frame );
            CHECK( wall_height( *frame, camera_side ) == Approx( .45f ) );
            CHECK( wall_height( *frame, -camera_side ) == Approx( fp3d_camera::floor_height ) );
            CHECK( wall_height( *frame, camera_side, true ) == Approx( fp3d_camera::floor_height ) );
            CHECK( wall_height( *frame, -camera_side, true ) == 0.f );
        }
    }
    scene.pointer_room.reset();
    const auto view = fp3d_camera::orbit_pose( {}, 0, 0 );
    const auto restored = prepare( scene, view, true, 800, 600, true );
    REQUIRE( restored );
    CHECK( wall_height( *restored, -1 ) == Approx( fp3d_camera::floor_height ) );
    CHECK( wall_height( *restored, 1 ) == Approx( fp3d_camera::floor_height ) );
}

TEST_CASE( "fp3d_live_cutaway_masks_restore_cached_roofs_and_keep_high_storeys",
           "[fp3d][cutaway][static_floor_cache]" )
{
    using namespace fp3d_gpu_world_qa;
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 0, 0, 4 );
    scene.camera_geometry = scene.camera_cutaway = true;
    scene.geometry_generation = 1;
    for( const int x : { 0, 4 } ) {
        for( const int z : { 0, 4, 5 } ) {
            auto &tile = scene.cells.emplace_back();
            tile.position = tripoint_abs_ms( x, 0, z );
            tile.terrain = "t_floor";
            tile.floor_present = true;
            tile.over_avatar_region = x == 0 && z >= 4;
        }
    }
    auto &facade = scene.cells.emplace_back();
    facade.position = tripoint_abs_ms( 8, 0, 7 );
    facade.terrain = "t_floor";
    facade.floor_present = true;
    auto &skylight = scene.cells.emplace_back();
    skylight.position = tripoint_abs_ms( 1, 0, 5 );
    skylight.terrain = "t_glass_roof";
    skylight.floor_present = true;
    skylight.over_avatar_region = true;
    auto &proxy = scene.cells.emplace_back();
    proxy.position = tripoint_abs_ms( 2, 0, 4 );
    proxy.terrain = "t_floor";
    proxy.cutaway_ceiling = true;
    proxy.over_avatar_region = true;
    auto &stairs = scene.cells.emplace_back();
    stairs.position = tripoint_abs_ms( 3, 0, 5 );
    stairs.terrain = "t_stairs_down";
    stairs.floor_present = stairs.goes_down = stairs.over_avatar_region = true;
    const auto view = fp3d_camera::orbit_pose( { 0, 60, 25 }, 2, 0 );
    terrain_index cache;
    const auto take = [&]() {
        return prepare( scene, view, true, 800, 600, true,
                        false, false, false, nullptr, nullptr, &cache );
    };
    const auto contains = [&]( const prepared_world &frame, int x, int z, bool shadow = false ) {
        for( const auto &draw : shadow ? frame.shadow_only_batches : frame.batches ) {
            for( unsigned n = 0; n < draw.instance_count; ++n ) {
                const auto &offset = frame.instances.at( draw.first_instance + n ).offset;
                if( offset[0] == x && offset[2] == 0 &&
                    offset[1] == ( z - scene.origin.z() ) * fp3d_camera::floor_height ) {
                    return true;
                }
            }
        }
        return false;
    };
    const auto normal = take();
    REQUIRE( normal );
    CHECK_FALSE( contains( *normal, 0, 5 ) );
    CHECK( contains( *normal, 4, 5 ) );
    CHECK( contains( *normal, 0, 5, true ) );
    CHECK_FALSE( contains( *normal, 1, 5, true ) );
    CHECK( contains( *normal, 2, 5, true ) );
    CHECK_FALSE( contains( *normal, 3, 5, true ) );
    const auto *chunks = cache.chunks.data();
    scene.pointer_room.emplace();
    scene.pointer_room->anchor = tripoint_abs_ms( 4, 0, 4 );
    scene.pointer_room->columns.insert( scene.pointer_room->anchor );
    const auto selected = take();
    REQUIRE( selected );
    CHECK( contains( *selected, 0, 5 ) );
    CHECK_FALSE( contains( *selected, 4, 5 ) );
    CHECK( contains( *selected, 4, 5, true ) );
    CHECK_FALSE( contains( *selected, 0, 5, true ) );
    CHECK( contains( *selected, 0, 4 ) );
    CHECK( contains( *selected, 4, 4 ) );
    CHECK( contains( *selected, 0, 0 ) );
    CHECK( contains( *selected, 4, 0 ) );
    CHECK( contains( *selected, 8, 7 ) );
    CHECK( cache.chunks.data() == chunks );
    // The same mask must also remove the roof from the picking ray.
    const auto floor_hit = fp3d_targeting::ray( scene, 0, 90, { 4, 0, 10 }, 30 );
    REQUIRE( floor_hit );
    CHECK( floor_hit->position == tripoint_abs_ms( 4, 0, 4 ) );
    scene.pointer_room.reset();
    const auto restored = take();
    REQUIRE( restored );
    CHECK_FALSE( contains( *restored, 0, 5 ) );
    CHECK( contains( *restored, 4, 5 ) );
    CHECK( cache.chunks.data() == chunks );
    CHECK( scene.cells.size() == 10 );
    const auto roof_hit = fp3d_targeting::ray( scene, 0, 90, { 4, 0, 10 }, 30 );
    REQUIRE( roof_hit );
    CHECK( roof_hit->position == tripoint_abs_ms( 4, 0, 5 ) );
}
#endif
