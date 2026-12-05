#include "catch/catch.hpp"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numeric>

#include "fp3d_vrm_animation.h"
#include "fp3d_vrm_loader.h"
#include "fp3d_vrm_model.h"
#include "fp3d_vrm_placement.h"
#include "fp3d_vrm_playback.h"
#include "fp3d_vrm_pose.h"
#include "fp3d_vrm_retarget.h"
#include "fp3d_vrm_rotation.h"
#include "fp3d_vrm_secondary.h"
#include "fp3d_vrm_skinning.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include "cata_scope_helpers.h"
#include "fp3d_vrm_expression.h"
#include "fp3d_vrm_face.h"
#include "fp3d_vrm_material_gpu.h"
#if defined(_WIN32)
#include "fp3d_vrm_shaders.inc"
#endif
#endif

namespace
{

fp3d_vrm::model model_with_pose( const char *hash, const float height )
{
    fp3d_vrm::model result;
    result.content_hash = hash;
    result.nodes.resize( 2 );
    result.nodes[1].parent = 0;
    result.nodes[1].rest_transform.translation[1] = height;
    return result;
}

} // namespace

TEST_CASE( "Player model textures retain the high bytes of 16-bit PNG channels",
           "[fp3d][vrm][mmd]" )
{
    // Both pixels use distinct high and low bytes, including unequal alpha.
    constexpr char rgb[] =
        "\x89\x50\x4e\x47\x0d\x0a\x1a\x0a\x00\x00\x00\x0d\x49\x48\x44"
        "\x52\x00\x00\x00\x02\x00\x00\x00\x01\x10\x02\x00\x00\x00\x2b"
        "\xd0\x34\x9e\x00\x00\x00\x15\x49\x44\x41\x54\x78\x9c\x63\xd8"
        "\xf3\x62\x8a\xa2\x43\xa3\x61\x7c\x79\x56\xe7\x12\x00\x27\x1e"
        "\x05\xb9\xe1\x9c\xeb\x82\x00\x00\x00\x00\x49\x45\x4e\x44\xae"
        "\x42\x60\x82";
    constexpr char rgba[] =
        "\x89\x50\x4e\x47\x0d\x0a\x1a\x0a\x00\x00\x00\x0d\x49\x48\x44"
        "\x52\x00\x00\x00\x02\x00\x00\x00\x01\x10\x06\x00\x00\x00\xa4"
        "\xb2\xa3\xc9\x00\x00\x00\x19\x49\x44\x41\x54\x78\x9c\x63\xd8"
        "\xf3\x62\x8a\xa2\x43\xe3\x0c\x21\xc3\xf8\xf2\xac\xce\x25\xba"
        "\xa7\x00\x40\x7c\x07\x5a\x40\x37\xfc\xa3\x00\x00\x00\x00\x49"
        "\x45\x4e\x44\xae\x42\x60\x82";
    const auto pmx = fp3d_vrm::decode_pmx_image( { rgb, sizeof( rgb ) - 1 }, 4096, false );
    CHECK( pmx.width == 2 );
    CHECK( pmx.height == 1 );
    CHECK( pmx.rgba == std::vector<std::uint8_t>{ 0xbc, 0x94, 0x40, 0xff, 0x31, 0x77, 0x89, 0xff } );
    const auto vrm = fp3d_vrm::decode_model_image( { rgba, sizeof( rgba ) - 1 }, 64 );
    CHECK( vrm.width == 2 );
    CHECK( vrm.height == 1 );
    CHECK( vrm.rgba == std::vector<std::uint8_t>{ 0xbc, 0x94, 0x40, 0x98, 0x31, 0x77, 0x89, 0x2d } );

    const std::vector<std::string_view> images{ { rgb, sizeof( rgb ) - 1 }, { rgba, sizeof( rgba ) - 1 } };
    const auto full_size = fp3d_vrm::decode_model_images( images, 16 );
    CHECK( full_size.at( 0 ).rgba == pmx.rgba );
    CHECK( full_size.at( 1 ).rgba == vrm.rgba );
    const auto fitted = fp3d_vrm::decode_model_images( images, 8 );
    CHECK( fitted.at( 0 ).width == 1 );
    CHECK( fitted.at( 0 ).height == 1 );
    CHECK( fitted.at( 1 ).width == 1 );
    CHECK( fitted.at( 1 ).height == 1 );
    CHECK( fitted.at( 0 ).rgba.size() + fitted.at( 1 ).rgba.size() == 8 );
    CHECK_THROWS( fp3d_vrm::decode_model_images( images, 7 ) );
}

#if defined(TILES) && defined(ENABLE_FP3D) && defined(_WIN32)
TEST_CASE( "Player GPU linear and PMX skinning apply the current pose once", "[fp3d][vrm][mmd]" )
{
    using namespace fp3d_vrm;
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope end_video( [] { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    const std::unique_ptr<SDL_GPUDevice, decltype( &SDL_DestroyGPUDevice )> device(
        SDL_CreateGPUDevice( SDL_GPU_SHADERFORMAT_DXBC, false, "direct3d12" ), SDL_DestroyGPUDevice );
    INFO( SDL_GetError() );
    REQUIRE( device );

    std::array<skin_vertex, 5> input{};
    for( auto &vertex : input ) {
        vertex.position = { 1.f, 2.f, 3.f };
        vertex.normal = { 0.f, 1.f, 0.f };
        vertex.tangent = { 1.f, 0.f, 0.f, 1.f };
        vertex.weights[0] = .25f;
        vertex.weights[1] = .75f;
        vertex.joints[1] = 1;
    }
    input[0].weights[0] = 1.f;
    input[0].weights[1] = 0.f;
    input[2].pmx_skin_mode = 1;
    input[3].pmx_skin_mode = 2;
    input[4].pmx_skin_mode = 4; // Soft pose begins at weight slot 1.
    std::array<skin_matrices, 2> palette{};
    for( auto &bone : palette ) {
        for( unsigned axis = 0; axis < 3; ++axis ) {
            bone.position[axis][axis] = bone.normal[axis][axis] = 1.f;
        }
    }
    palette[0].position[0][3] = .5f;
    palette[1].position[0][3] = -.3f;
    const vertex_morph_delta delta{};
    const std::array<float, 8> weights{ 0.f, 1.f, 4.f, 5.f, 6.f, 0.f, 1.f, 0.f };
    const auto upload = [&]( fp3d_gpu::upload_buffer &buffer, const auto &data ) {
        REQUIRE( buffer.initialize( device.get(), sizeof( data ), SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ ) );
        REQUIRE( buffer.stage( &data, sizeof( data ) ) );
    };
    std::array<fp3d_gpu::upload_buffer, 4> uploads;
    upload( uploads[0], input );
    upload( uploads[1], palette );
    upload( uploads[2], delta );
    upload( uploads[3], weights );

    SDL_GPUComputePipelineCreateInfo info{};
    info.code = fp3d_gpu_shader_bytes::vrm_iris_compute;
    info.code_size = sizeof( fp3d_gpu_shader_bytes::vrm_iris_compute );
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_DXBC;
    info.num_readonly_storage_buffers = 4;
    info.num_readwrite_storage_buffers = 3;
    info.num_uniform_buffers = 1;
    info.threadcount_x = 64;
    info.threadcount_y = info.threadcount_z = 1;
    auto *pipeline = SDL_CreateGPUComputePipeline( device.get(), &info );
    REQUIRE( pipeline );
    on_out_of_scope release_pipeline( [&] { SDL_ReleaseGPUComputePipeline( device.get(), pipeline ); } );

    std::array<fp3d_geometry::vertex, input.size()> result{};
    std::array<SDL_GPUStorageBufferReadWriteBinding, 3> output{};
    on_out_of_scope release_output( [&] {
        for( const auto &target : output ) {
            if( target.buffer ) {
                SDL_ReleaseGPUBuffer( device.get(), target.buffer );
            }
        }
    } );
    const std::array<Uint32, 3> sizes{ sizeof( result ), input.size() * sizeof( Uint32 ), sizeof( Uint32 ) };
    for( unsigned i = 0; i < output.size(); ++i ) {
        SDL_GPUBufferCreateInfo target{};
        target.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
        target.size = sizes[i];
        output[i].buffer = SDL_CreateGPUBuffer( device.get(), &target );
        REQUIRE( output[i].buffer );
    }
    SDL_GPUTransferBufferCreateInfo transfer{};
    transfer.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    transfer.size = sizeof( result );
    auto *readback = SDL_CreateGPUTransferBuffer( device.get(), &transfer );
    REQUIRE( readback );
    on_out_of_scope release_readback( [&] { SDL_ReleaseGPUTransferBuffer( device.get(), readback ); } );

    auto *commands = SDL_AcquireGPUCommandBuffer( device.get() );
    REQUIRE( commands );
    auto *copy = SDL_BeginGPUCopyPass( commands );
    REQUIRE( copy );
    for( auto &buffer : uploads ) {
        REQUIRE( buffer.record( copy ) );
    }
    SDL_EndGPUCopyPass( copy );
    auto *pass = SDL_BeginGPUComputePass( commands, nullptr, 0, output.data(), output.size() );
    REQUIRE( pass );
    SDL_BindGPUComputePipeline( pass, pipeline );
    SDL_GPUBuffer *inputs[] = { uploads[0].get(), uploads[1].get(), uploads[2].get(), uploads[3].get() };
    SDL_BindGPUComputeStorageBuffers( pass, 0, inputs, std::size( inputs ) );
    struct {
        std::array<Uint32, 4> draw{};
        vec4 origin{};
        vec4 uv{ 0.f, 0.f, 1.f, 1.f };
        vec4 color{ 1.f, 1.f, 1.f, 1.f };
        vec4 heading{ 1.f, 0.f, 1.f, 0.f };
        std::array<Uint32, 4> light{};
    } uniforms;
    uniforms.draw[1] = input.size();
    SDL_PushGPUComputeUniformData( commands, 0, &uniforms, sizeof( uniforms ) );
    SDL_DispatchGPUCompute( pass, 1, 1, 1 );
    SDL_EndGPUComputePass( pass );
    copy = SDL_BeginGPUCopyPass( commands );
    REQUIRE( copy );
    const SDL_GPUBufferRegion region{ output[0].buffer, 0, sizeof( result ) };
    const SDL_GPUTransferBufferLocation location{ readback, 0 };
    SDL_DownloadFromGPUBuffer( copy, &region, &location );
    SDL_EndGPUCopyPass( copy );
    auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence( commands );
    REQUIRE( fence );
    on_out_of_scope release_fence( [&] { SDL_ReleaseGPUFence( device.get(), fence ); } );
    REQUIRE( SDL_WaitForGPUFences( device.get(), true, &fence, 1 ) );
    const auto *mapped = SDL_MapGPUTransferBuffer( device.get(), readback, false );
    REQUIRE( mapped );
    std::memcpy( result.data(), mapped, sizeof( result ) );
    SDL_UnmapGPUTransferBuffer( device.get(), readback );
    const std::array<vec3, 5> expected{ vec3{ 1.5f, 2.f, 3.f }, vec3{ .9f, 2.f, 3.f }, vec3{ .9f, 2.f, 3.f },
                                       vec3{ .9f, 2.f, 3.f }, vec3{ 4.f, 5.f, 6.f } };
    for( unsigned i = 0; i < result.size(); ++i ) {
        CAPTURE( i );
        for( unsigned axis = 0; axis < 3; ++axis ) {
            CHECK( result[i].position[axis] == Approx( expected[i][axis] ) );
        }
    }
}
#endif

TEST_CASE( "VRM gameplay playback follows only completed steps and holds the death endpoint",
           "[fp3d][vrm]" )
{
    using namespace fp3d_vrm;
    retargeted_animations library;
    for( auto &clip : library.clips ) {
        clip.duration = 2.f;
    }
    library.clips[static_cast<unsigned>( player_action::run )].duration = 1.f;
    player_playback playback;
    locomotion_input input;
    CHECK( playback.update( 100, input, library ).sample.action == player_action::idle );
    input.step = successful_step{ 110, player_action::walk };
    auto step = playback.update( 110, input, library );
    CHECK( step.sample.action == player_action::walk );
    CHECK( step.changed );
    CHECK( step.fade == 0.f );
    input.step = successful_step{ 220, player_action::walk };
    step = playback.update( 220, input, library );
    CHECK_FALSE( step.changed );
    CHECK( step.sample.time == Approx( .11f ) );
    input.step = successful_step{ 250, player_action::run };
    step = playback.update( 250, input, library );
    CHECK( step.sample.action == player_action::run );
    CHECK( step.sample.time == Approx( .07f ) );
    input.crouching = true;
    CHECK( playback.update( 270, input, library ).sample.action == player_action::crouch_idle );
    input.step = successful_step{ 530, player_action::crouch_walk };
    CHECK( playback.update( 530, input, library ).sample.action == player_action::crouch_walk );
    CHECK( playback.update( 870, input, library ).sample.action == player_action::crouch_idle );
    input.crouching = false;
    CHECK( playback.update( 900, input, library ).sample.action == player_action::idle );
    input.death = 910;
    const auto died = playback.update( 920, input, library );
    CHECK( died.sample.action == player_action::death );
    CHECK( died.sample.time == Approx( .01f ) );
    CHECK( died.fade == 1.f );
    input.death = std::nullopt;
    input.step = successful_step{ 3000, player_action::run };
    const auto ended = playback.update( 3000, input, library );
    CHECK( ended.sample.action == player_action::death );
    CHECK( ended.sample.time == 2.f );
    CHECK( playback.update( 4000, input, library ).sample.time == 2.f );
}

TEST_CASE( "VRM placement interpolates only successful steps and faces all eight world directions",
           "[fp3d][vrm]" )
{
    using namespace fp3d_vrm;
    const player_cell origin{ 0, 0, 0 };
    const std::array<player_cell, 8> steps{ {
            { 0, -1, 0 }, { 1, -1, 0 }, { 1, 0, 0 }, { 1, 1, 0 },
            { 0, 1, 0 }, { -1, 1, 0 }, { -1, 0, 0 }, { -1, -1, 0 }
        }
    };
    for( unsigned direction = 0; direction < steps.size(); ++direction ) {
        player_placement player;
        const auto &goal = steps[direction];
        REQUIRE( player.move( origin, goal, player_action::walk, 0 ) );
        const auto started = player.update( goal, 0 );
        CHECK( started.offset[0] == -goal[0] );
        CHECK( started.offset[2] == -goal[1] );
        const auto middle = player.update( goal, 63 );
        CHECK( middle.offset[0] == -.5f * goal[0] );
        CHECK( middle.offset[2] == -.5f * goal[1] );
        const auto stopped = player.update( goal, 150 );
        CHECK( stopped.offset == vec3{} );
        CHECK( std::remainder( stopped.heading - direction * 45.f, 360.f ) == Approx( 0.f ).margin( .001f ) );
        CHECK( !player.move( goal, goal, player_action::run, 160 ) );
        CHECK( player.update( goal, 180 ).heading == stopped.heading );
    }

    player_placement player;
    const player_cell east{ 1, 0, 0 };
    const player_cell east_twice{ 2, 0, 0 };
    REQUIRE( player.move( origin, east, player_action::walk, 100 ) );
    const auto before = player.update( east, 175 );
    REQUIRE( player.move( east, east_twice, player_action::run, 175 ) );
    CHECK( 2.f + player.update( east_twice, 175 ).offset[0] == Approx( 1.f + before.offset[0] ) );
    CHECK( player.update( east_twice, 270 ).offset == vec3{} );
    const player_cell upstairs{ 2, 0, 1 };
    CHECK( !player.move( east_twice, upstairs, player_action::walk, 275 ) );
    CHECK( player.update( upstairs, 275 ).offset == vec3{} );
    const auto teleport = player.update( player_cell{ 5000, -3000, 0 }, 350 );
    CHECK( teleport.relocated );
    CHECK( teleport.offset == vec3{} );
}

TEST_CASE( "VRM first-person striding follows camera-relative movement",
           "[fp3d][vrm][camera]" )
{
    using namespace fp3d_vrm;
    const auto north = orient_stride( { 0.f, -1.f }, 1.f, 0.f );
    CHECK( north.rate == 1.f );
    CHECK( north.lower_body_yaw == 0.f );
    CHECK( orient_stride( { 0.f, 1.f }, 1.f, 0.f ).rate == -1.f );
    CHECK( orient_stride( { 1.f, 0.f }, 0.f, 1.f ).rate == 1.f );
    CHECK( orient_stride( { 1.f, 0.f }, 1.f, 0.f ).lower_body_yaw == -38.f );
    CHECK( orient_stride( { -1.f, 0.f }, 1.f, 0.f ).lower_body_yaw == 38.f );

    retargeted_animations library;
    for( auto &clip : library.clips ) {
        clip.duration = 1.f;
    }
    locomotion_input motion;
    motion.step = successful_step{ 100, player_action::walk, { 0.f, 1.f } };
    player_playback playback;
    REQUIRE( playback.update( 100, motion, library, -1.f ).sample.action == player_action::walk );
    CHECK( playback.update( 150, motion, library, -1.f ).sample.time == Approx( .95f ) );
    CHECK( playback.update( 200, motion, library, 1.f ).sample.time == Approx( 0.f ).margin( .0001f ) );
}

TEST_CASE( "VRM free camera preserves last facing until native movement", "[fp3d][vrm][camera]" )
{
    using namespace fp3d_vrm;
    player_placement player;
    const player_cell origin{ 0, 0, 0 };
    const player_cell north{ 0, -1, 0 };
    player.update( origin, 100 );
    player.preserve_heading( 135.f, 110 );
    CHECK( player.update( origin, 110 ).heading == Approx( 135.f ) );
    CHECK( player.update( origin, 350 ).heading == Approx( 135.f ) );
    REQUIRE( player.move( origin, north, player_action::walk, 400 ) );
    CHECK( player.update( north, 400 ).heading == Approx( 135.f ) );
    CHECK( player.update( north, 460 ).heading == Approx( 67.5f ) );
    CHECK( player.update( north, 550 ).heading == Approx( 0.f ).margin( .001f ) );
    player.preserve_heading( 270.f, 600 );
    CHECK( player.update( north, 700 ).heading == Approx( -90.f ) );
}


TEST_CASE( "VRM right-drag viewing retains heading until a confirmed move takes over",
           "[fp3d][vrm][camera]" )
{
    using namespace fp3d_vrm;
    player_placement player;
    const player_cell origin{ 0, 0, 0 };
    const player_cell north{ 0, -1, 0 };
    const vec2 east{ 12.f, 0.f };
    player.update( origin, 0 );
    CHECK( !player.observe_drag( false, east, 30 ) );
    CHECK( player.update( origin, 200 ).heading == 0.f );
    CHECK( player.observe_drag( true, east, 300 ) );
    const auto halfway = player.update( origin, 360 );
    CHECK( halfway.heading == Approx( 45.f ) );
    CHECK( halfway.offset == vec3{} );
    CHECK( !player.observe_drag( false, std::nullopt, 400 ) );
    CHECK( player.update( origin, 500 ).heading == Approx( 90.f ) );
    CHECK( player.observe_drag( true, east, 550 ) );
    REQUIRE( player.move( origin, north, player_action::walk, 600 ) );
    CHECK( !player.observe_drag( true, east, 640 ) );
    CHECK( !player.observe_drag( true, std::nullopt, 680 ) );
    CHECK( player.update( north, 730 ).heading == Approx( 0.f ).margin( .001f ) );
    CHECK( !player.observe_drag( false, std::nullopt, 750 ) );
    CHECK( player.observe_drag( true, east, 800 ) );
    CHECK( player.update( north, 950 ).heading == Approx( 90.f ) );
}

TEST_CASE( "VRM secondary motion resolves dependent rotation, roll and aim constraints",
           "[fp3d][vrm]" )
{
    using namespace fp3d_vrm;
    auto resource = std::make_shared<model>();
    resource->nodes.resize( 4 );
    resource->node_order = { 0, 1, 2, 3 };
    resource->nodes[0].rest_transform.translation[0] = 1.f;
    resource->constraints = {
        { 1, 0, constraint_kind::rotation, {}, .5f },
        { 2, 1, constraint_kind::roll, { 0.f, 1.f, 0.f }, 1.f },
        { 3, 0, constraint_kind::aim, { 0.f, 0.f, 1.f }, 1.f }
    };
    instance avatar( resource );
    avatar.local_transform( 0 ).rotation = { 0.f, .707106781f, 0.f, .707106781f };
    secondary_motion effect;
    effect.initialize( *resource );
    effect.apply( avatar, 0, {} );
    CHECK( effect.constraint_count() == 3 );
    CHECK( rotate_vector( avatar.pose()[1].rotation, { 0.f, 0.f, 1.f } )[0] == Approx( .70710678f ) );
    CHECK( rotate_vector( avatar.pose()[2].rotation, { 0.f, 0.f, 1.f } )[0] == Approx( .70710678f ) );
    CHECK( rotate_vector( avatar.pose()[3].rotation, { 0.f, 0.f, 1.f } )[0] == Approx( 1.f ) );
    effect.clear_frame_pose( avatar );
    CHECK( avatar.pose()[1].rotation == identity_rotation );
    CHECK( avatar.pose()[2].rotation == identity_rotation );
    CHECK( avatar.pose()[3].rotation == identity_rotation );
}

TEST_CASE( "VRM springs keep fixed bone length, respond to colliders, and reset on a floor change",
           "[fp3d][vrm]" )
{
    using namespace fp3d_vrm;
    auto resource = std::make_shared<model>();
    resource->nodes.resize( 3 );
    resource->node_order = { 0, 1, 2 };
    resource->nodes[1].parent = 0;
    resource->nodes[1].rest_transform.translation = { 0.f, -.5f, 0.f };
    resource->springs.push_back( { { { 0, .015f, 1.f, 0.f, { 0.f, -1.f, 0.f }, .5f },
                                    { 1, 0.f, 1.f, 0.f, { 0.f, -1.f, 0.f }, .5f } },
                                   { 0 }, std::nullopt, false } );
    resource->colliders.push_back( { 2, { .05f, -.5f, -.3f }, .12f, vec3{ .05f, -.5f, .3f } } );
    instance avatar( resource );
    secondary_motion effect;
    effect.initialize( *resource );
    secondary_view view;
    view.tile = { 0, 0, 0 };
    effect.apply( avatar, 0, view );
    effect.clear_frame_pose( avatar );
    effect.apply( avatar, 17, view );
    CHECK( effect.spring_count() == 1 );
    const auto tail = rotate_vector( avatar.pose()[0].rotation, resource->nodes[1].rest_transform.translation );
    CHECK( tail[0] < -.08f );
    CHECK( std::hypot( tail[0], tail[1], tail[2] ) == Approx( .5f ) );
    CHECK( std::hypot( tail[0] - .05f, tail[1] + .5f ) >= .133f );

    effect.clear_frame_pose( avatar );
    view.tile = { 0, 0, 1 };
    effect.apply( avatar, 34, view );
    CHECK( avatar.pose()[0].rotation == identity_rotation );
    CHECK( effect.spring_displacement() == 0.f );

    effect.clear_frame_pose( avatar );
    view.tile = { 42, 0, 1 };
    effect.apply( avatar, 51, view );
    CHECK( avatar.pose()[0].rotation == identity_rotation );
    view.springs_enabled = false;
    effect.clear_frame_pose( avatar );
    effect.apply( avatar, 200, view );
    CHECK( avatar.pose()[0].rotation == identity_rotation );
}

TEST_CASE( "The bundled VRM animation library supplies six stationary player actions",
           "[.][fp3d][vrm][asset]" )
{
    using namespace fp3d_vrm;
    const char *filename = std::getenv( "CDDA_VRM_TEST_ANIMATIONS" );
    REQUIRE( filename );
    std::ifstream stream( std::filesystem::u8path( filename ), std::ios::binary );
    REQUIRE( stream );
    std::string bytes( ( std::istreambuf_iterator<char>( stream ) ), {} );
    const auto animations = load_player_animations( bytes );
    CHECK( animations.content_hash == animation_bundle_sha256 );
    CHECK( animations.rig.meshes.empty() );
    CHECK( animations.rig.nodes.size() == 54 );
    const std::array<float, 6> durations{ 2.5f, 4.f / 3.f, 2.f / 3.f, 44.f / 15.f, 2.f, 2.4f };
    for( std::size_t i = 0; i < animations.clips.size(); ++i ) {
        CAPTURE( player_action_names[i] );
        const auto &clip = animations.clips[i];
        CHECK( clip.duration == Approx( durations[i] ) );
        CHECK( clip.loops == ( i != static_cast<std::size_t>( player_action::death ) ) );
        CHECK( clip.tracks.size() == 53 );
        const auto hips = std::find_if( clip.tracks.begin(), clip.tracks.end(), []( const auto &track ) {
            return track.kind == track_kind::translation;
        } );
        REQUIRE( hips != clip.tracks.end() );
        const auto &bone = animations.rig.nodes[hips->node];
        CHECK( bone.name == "DEF-hips" );
        for( const auto &translation : hips->values ) {
            CHECK( translation[0] == Approx( bone.rest_transform.translation[0] ) );
            CHECK( translation[1] == Approx( bone.rest_transform.translation[1] ) );
        }
    }
    bytes.back() ^= 1;
    CHECK_THROWS_WITH( load_player_animations( bytes ), "Bundled player animation checksum does not match" );
}

TEST_CASE( "Public actions retarget and blend on VRM 0.x and 1.0 humanoids", "[.][fp3d][vrm][asset]" )
{
    using namespace fp3d_vrm;
    const auto read_fixture = []( const char *variable ) {
        const char *path = std::getenv( variable );
        REQUIRE( path );
        std::ifstream input( std::filesystem::u8path( path ), std::ios::binary );
        REQUIRE( input );
        return std::string( std::istreambuf_iterator<char>( input ), {} );
    };
    const auto actions = load_player_animations( read_fixture( "CDDA_VRM_TEST_ANIMATIONS" ) );
    for( const char *fixture : { "CDDA_VRM_TEST_MODEL", "CDDA_VRM_TEST_LEGACY" } ) {
        CAPTURE( fixture );
        const auto resource = std::make_shared<const model>( load_model( read_fixture( fixture ) ) );
        const auto clips = retarget_player_animations( *resource, actions );
        REQUIRE( clips.nodes.size() >= 15 );
        CHECK( clips.hips == resource->humanoid.at( "hips" ) );
        instance avatar( resource );
        apply_player_animation( avatar, clips, { player_action::idle, 0.f } );
        const auto standing = avatar.pose();
        apply_player_animation( avatar, clips, { player_action::crouch_idle, 0.f } );
        const auto crouched = avatar.pose();
        CHECK( world_matrices( *resource, &crouched )[clips.hips][13] <
               world_matrices( *resource, &standing )[clips.hips][13] - .1f );
        apply_player_animation( avatar, clips, { player_action::idle, 0.f },
                                animation_sample{ player_action::crouch_idle, 0.f }, .5f );
        CHECK( avatar.pose()[clips.hips].translation[1] == Approx( .5f * (
                   standing[clips.hips].translation[1] + crouched[clips.hips].translation[1] ) ) );
        CHECK( avatar.pose()[clips.hips].rotation != standing[clips.hips].rotation );
        for( unsigned i = 0; i < clips.clips.size(); ++i ) {
            const auto &clip = clips.clips[i];
            CAPTURE( player_action_names[i] );
            REQUIRE( clip.frames.size() >= 2 );
            CHECK( clip.frames.front().rotations.size() == clips.nodes.size() );
            const auto action = static_cast<player_action>( i );
            const float initial = clip.loops ? .27f : clip.duration;
            apply_player_animation( avatar, clips, { action, initial } );
            const auto local = avatar.pose();
            apply_player_animation( avatar, clips, { action, initial + clip.duration } );
            for( const auto node : clips.nodes ) {
                CHECK( avatar.pose()[node].rotation[3] == Approx( local[node].rotation[3] ).margin( .0001f ) );
            }
            const auto matrix = world_matrices( *resource, &avatar.pose() );
            CHECK( std::abs( matrix[clips.hips][12] ) < 1.f );
            CHECK( std::abs( matrix[clips.hips][14] ) < 1.f );
        }
        CHECK( resource->nodes[clips.hips].rest_transform == rest_pose( *resource )[clips.hips] );
    }
}

TEST_CASE( "Shipped activity animation banks validate and loop in place", "[.][fp3d][vrm][asset]" )
{
    using namespace fp3d_vrm;
    const char *filename = std::getenv( "CDDA_VRM_TEST_ANIMATIONS" );
    REQUIRE( filename );
    const auto directory = std::filesystem::u8path( filename ).parent_path();
    std::size_t action = 0;
    for( std::size_t bank = 0; bank < activity_banks.size(); ++bank ) {
        const auto &definition = activity_banks[bank];
        CAPTURE( definition.file );
        std::ifstream stream( directory / definition.file, std::ios::binary );
        REQUIRE( stream );
        std::string bytes( std::istreambuf_iterator<char>( stream ), {} );
        const auto animations = load_activity_animations( bytes, bank );
        REQUIRE( action == static_cast<std::size_t>( definition.first ) );
        CHECK( animations.content_hash == definition.sha256 );
        CHECK( animations.rig.meshes.empty() );
        for( const auto &clip : animations.clips ) {
            const auto &entry = fp3d_player_model::activity_clips.at( action++ );
            CAPTURE( entry.name );
            CHECK( clip.loops == entry.loops );
            CHECK( clip.duration > 0.f );
            CHECK( clip.tracks.size() >= 18 );
            for( const auto &track : clip.tracks ) {
                if( !clip.loops || track.kind != track_kind::rotation ) {
                    continue;
                }
                const auto &start = track.values.front();
                const auto &end = track.values.back();
                const float agreement = std::inner_product( start.begin(), start.end(), end.begin(), 0.f );
                CHECK( std::abs( agreement ) == Approx( 1.f ).margin( .001f ) );
            }
        }
        REQUIRE( action == static_cast<std::size_t>( definition.end ) );
        bytes.back() ^= 1;
        CHECK_THROWS_WITH( load_activity_animations( bytes, bank ),
                           "Bundled player animation checksum does not match" );
    }
    CHECK( action == fp3d_player_model::activity_clips.size() );
}

TEST_CASE( "Persistent avatar activities continue under interrupted one shots", "[fp3d][vrm][mmd]" )
{
    using namespace fp3d_player_model;
    activity_playback controller;
    activity_durations duration{};
    duration[static_cast<unsigned>( activity_action::driving )] = .30f;
    duration[static_cast<unsigned>( activity_action::melee )] = .25f;
    duration[static_cast<unsigned>( activity_action::hit )] = .20f;
    activity_input input;
    input.full_body = activity_action::driving;
    controller.update( 0, input, duration, false );
    controller.update( 75, input, duration, false );
    auto pose = controller.update( 150, input, duration, false );
    REQUIRE( pose[1].action == activity_action::driving );
    CHECK( pose[1].weight == 1.f );
    input.one_shot = activity_event{ activity_action::melee, 1 };
    controller.update( 175, input, duration, false );
    pose = controller.update( 250, input, duration, false );
    CHECK( pose[1].time == Approx( .25f ) );
    CHECK( pose[5].action == activity_action::melee );
    CHECK( pose[5].time == Approx( .075f ) );
    CHECK( pose[5].weight > .5f );
    input.one_shot = activity_event{ activity_action::hit, 2 };
    pose = controller.update( 310, input, duration, false );
    CHECK( pose[1].time == Approx( .01f ) );
    CHECK( pose[4].action == activity_action::melee );
    CHECK( pose[5].action == activity_action::hit );
    CHECK( pose[5].time == 0.f );
    for( const unsigned tick : { 410u, 510u, 610u, 710u } ) {
        pose = controller.update( tick, input, duration, false );
    }
    CHECK( pose[4].weight == 0.f );
    CHECK( pose[5].weight == 0.f );
    CHECK( pose[1].weight == 1.f );
    CHECK( pose[1].time == Approx( .11f ) );
    input.full_body.reset();
    pose = controller.update( 750, input, duration, false );
    CHECK( pose[0].weight == 1.f );
    pose = controller.update( 820, input, duration, false );
    CHECK( pose[0].weight == Approx( .5f ) );
}

TEST_CASE( "Shared activity poses preserve a crouch under upper-body attacks", "[.][fp3d][vrm][asset]" )
{
    using namespace fp3d_vrm;
    const auto read = []( const std::filesystem::path &path ) {
        std::ifstream stream( path, std::ios::binary );
        REQUIRE( stream );
        return std::string( std::istreambuf_iterator<char>( stream ), {} );
    };
    const char *animations_path = std::getenv( "CDDA_VRM_TEST_ANIMATIONS" );
    REQUIRE( animations_path );
    const auto base = std::filesystem::u8path( animations_path );
    const auto shared = load_player_animations( read( base ) );
    for( const auto *fixture : { "CDDA_VRM_TEST_LEGACY", "CDDA_VRM_TEST_MODEL" } ) {
        CAPTURE( fixture );
        const char *path = std::getenv( fixture );
        REQUIRE( path );
        const auto model = std::make_shared<const fp3d_vrm::model>(
                               load_model( read( std::filesystem::u8path( path ) ) ) );
        retargeted_activities motions;
        for( std::size_t i = 0; i < activity_banks.size(); ++i ) {
            const auto input = load_activity_animations( read( base.parent_path() / activity_banks[i].file ), i );
            motions.banks[i] = retarget_activity_animations( *model, input, activity_banks[i].first );
            CHECK( motions.banks[i]->clips.size() == input.clips.size() );
        }
        instance avatar( model );
        const auto core = retarget_player_animations( *model, shared );
        apply_player_animation( avatar, core, { player_action::crouch_idle, .23f } );
        const auto crouch = avatar.pose();
        activity_layers layers{};
        layers[0] = { activity_action::melee, .65f, 1.f };
        apply_activity_pose( avatar, motions, layers );
        for( const auto *role : { "hips", "leftUpperLeg", "rightUpperLeg", "leftFoot", "rightFoot" } ) {
            const auto node = model->humanoid.at( role );
            CHECK( avatar.pose()[node] == crouch[node] );
        }
        const auto arm = model->humanoid.at( "rightUpperArm" );
        CHECK( avatar.pose()[arm].rotation != crouch[arm].rotation );
        const auto lying = world_matrices( *model, &avatar.pose() )[core.hips][13];
        layers[0] = { activity_action::sleep, .5f, 1.f };
        apply_activity_pose( avatar, motions, layers );
        const auto sleep_height = world_matrices( *model, &avatar.pose() )[core.hips][13];
        CHECK( sleep_height < lying - .1f );
    }
}

TEST_CASE( "VRM node matrices retain translation, orientation and reflected scale", "[fp3d][vrm]" )
{
    using namespace fp3d_vrm;
    node_transform pose;
    pose.translation = { -2.f, 3.f, .5f };
    pose.rotation = { .70710678f, .70710678f, 0.f, 0.f };
    pose.scale = { -1.f, .33f, 2.f };
    auto matrix = local_matrix( pose );
    const auto recovered = decompose_local_matrix( matrix );
    REQUIRE( recovered );
    const auto converted = local_matrix( *recovered );
    for( std::size_t i = 0; i < matrix.size(); ++i ) {
        CHECK( converted[i] == Approx( matrix[i] ).margin( 1e-6f ) );
    }
    matrix[4] += .1f;
    matrix[5] += .1f;
    CHECK_FALSE( decompose_local_matrix( matrix ) );
}

TEST_CASE( "VRM palette skins across both weight sets and applies inverse bind", "[fp3d][vrm]" )
{
    using namespace fp3d_vrm;
    auto resource = model_with_pose( "skin", 2.f );
    resource.node_order = { 0, 1 };
    auto &skeleton = resource.skins.emplace_back();
    skeleton.joints = { 0, 1 };
    node_transform inverse_child;
    inverse_child.translation[1] = -2.f;
    skeleton.inverse_bind = { identity_matrix, local_matrix( inverse_child ) };
    const std::vector<pose_joint> bindings{ { 0, 0, 0 }, { 1, 0, 1 }, { 1, std::nullopt } };

    skin_vertex sample;
    sample.position = { 1.f, 2.f, 1.f };
    sample.joints[7] = 1;
    sample.weights[0] = .25f;
    sample.weights[7] = .75f;
    const vec3 offset{ 0.f, -.5f, 0.f };
    std::vector<skin_matrices> palette;
    skin_palette( resource, bindings, world_matrices( resource ), offset, palette );
    REQUIRE( palette.size() == 3 );
    CHECK( skin_position( sample, palette ) == vec3{ -1.f, 1.5f, -1.f } );
    CHECK( palette[2].position[1] == vec4{ 0.f, 1.f, 0.f, 1.5f } );

    instance posed( std::make_shared<const model>( resource ) );
    posed.local_transform( 1 ).rotation = { 0.f, 0.f, .70710678f, .70710678f };
    skin_palette( resource, bindings, world_matrices( resource, &posed.pose() ), offset, palette );
    const auto result = skin_position( sample, palette );
    CHECK( result[0] == Approx( -.25f ).margin( .00001 ) );
    CHECK( result[1] == Approx( 2.25f ) );
    CHECK( result[2] == Approx( -1.f ) );
    CHECK( palette[1].normal[1][0] == Approx( 1.f ) );
    CHECK( palette[1].normal[1][3] == 0.f );
}

#if defined(TILES) && defined(ENABLE_FP3D)
TEST_CASE( "VRM expressions combine morphs, material deltas and procedural overrides", "[fp3d][vrm]" )
{
    using namespace fp3d_vrm;
    model resource;
    resource.materials.resize( 1 );
    auto &source = resource.materials.front();
    source.base_color = { .5f, .5f, .5f, 1.f };
    source.base.texture = 0;
    source.base.offset = { .2f, .4f };
    source.toon.emplace();
    source.toon->matcap_texture.texture = 1;
    source.toon->matcap_texture.offset = { .3f, .6f };
    source.toon->shade_texture.texture = 2;
    const std::vector<gpu_material> base{ make_gpu_material( source ) };

    auto &happy = resource.expressions["happy"];
    happy.blink = override_mode::blend;
    happy.look_at = override_mode::blend;
    happy.morphs = { { 0, 0, .8f } };
    happy.colors = { { 0, "color", { 1.f, 0.f, .5f, .4f } } };
    happy.texture_transforms = { { 0, { 2.f, 3.f }, { .6f, .8f } } };
    auto &angry = resource.expressions["angry"];
    angry.binary = true;
    angry.blink = override_mode::block;
    angry.mouth = override_mode::block;
    angry.morphs = { { 0, 0, .2f } };
    angry.colors = { { 0, "color", { .2f, .4f, 1.f, 1.f } } };
    auto &blink = resource.expressions["blink"];
    blink.morphs = { { 0, 1, 1.f } };
    blink.blink = override_mode::block;
    resource.expressions["lookLeft"].morphs = { { 0, 2, 1.f } };
    resource.expressions["lookLeft"].binary = true;
    resource.expressions["aa"].morphs = { { 0, 3, 1.f } };

    expression_player player;
    player.initialize( resource, { 0 }, { .2f, 0.f, 0.f, 0.f, .3f }, base );
    std::vector<float> weights;
    std::vector<material_uniforms> materials;
    REQUIRE( player.resolve( base, weights, materials ) );
    CHECK( weights == std::vector<float>{ 0.f, 0.f, 0.f, 0.f, .3f } );
    CHECK( !player.resolve( base, weights, materials ) );

    player.weight( "happy", .5f );
    player.weight( "angry", .5f );
    player.weight( "blink", 1.f );
    player.weight( "lookLeft", 1.f );
    player.weight( "aa", 1.f );
    REQUIRE( player.resolve( base, weights, materials ) );
    CHECK( weights == std::vector<float>{ .4f, .5f, 0.f, 1.f, .3f } );
    CHECK( materials[0].base == vec4{ .75f, .25f, .5f, .7f } );
    const vec4 expected_base_uv{ .4f, .6f, 1.5f, 2.f };
    for( unsigned i = 0; i < expected_base_uv.size(); ++i ) {
        CHECK( materials[0].texture_transform[base_slot].offset_scale[i] == Approx( expected_base_uv[i] ) );
    }
    CHECK( materials[0].texture_transform[shade_slot].offset_scale == vec4{ .3f, .4f, 1.5f, 2.f } );
    CHECK( materials[0].texture_transform[matcap_slot].offset_scale == vec4{ .3f, .6f, 1.f, 1.f } );

    player.weight( "angry", .51f );
    REQUIRE( player.resolve( base, weights, materials ) );
    CHECK( weights[0] == Approx( .6f ) );
    CHECK( weights[1] == 0.f );
    CHECK( weights[3] == 0.f );
    CHECK( materials[0].base[0] == Approx( .45f ) );
    CHECK( materials[0].base[2] == 1.f );
}

TEST_CASE( "VRM face uses visual time and detects only identifiable eyelid morphs", "[fp3d][vrm]" )
{
    using namespace fp3d_vrm;
    blink_clock clock( 42 );
    auto first = std::uint64_t( 0 );
    float peak = 0.f;
    for( std::uint64_t t = 0; t <= 6300; t += 5 ) {
        const float blink = clock.sample( t, true, false );
        if( blink > 0.f && first == 0 ) {
            first = t;
        }
        peak = std::max( blink, peak );
    }
    CHECK( first >= 2000 );
    CHECK( first <= 6075 );
    CHECK( peak == 1.f );
    CHECK( clock.sample( 7000, false, false ) == 0.f );

    model resource;
    resource.nodes.resize( 1 );
    resource.nodes.front().mesh = 0;
    resource.meshes.resize( 1 );
    auto &mesh = resource.meshes.front();
    mesh.morph_names = { "EyeBlinkLeft", "Blink_R", "SmileBlink" };
    mesh.primitives.resize( 1 );
    auto &morphs = mesh.primitives.front().morphs;
    morphs.resize( 3 );
    morphs[0].positions = { { 0.f, .1f, 0.f } };
    morphs[2].positions = { { 0.f, .1f, 0.f } };
    expression_player expressions;
    expressions.initialize( resource, { 0 }, { 0.f, 0.f, 0.f }, {} );
    CHECK( expressions.uses_eyelid_fallback() );
    CHECK( expressions.has( "blinkLeft" ) );
    CHECK( !expressions.has( "blinkRight" ) );
    CHECK( !expressions.has( "blink" ) );
    expressions.weight( "blinkLeft", 1.f );
    std::vector<float> weights;
    std::vector<material_uniforms> materials;
    REQUIRE( expressions.resolve( {}, weights, materials ) );
    CHECK( weights == std::vector<float>{ 1.f, 0.f, 0.f } );
}

TEST_CASE( "VRM eye tracking uses bone ranges and legacy gaze curves", "[fp3d][vrm]" )
{
    using namespace fp3d_vrm;
    const angle_range curve{ 90.f, 2.f, { 0.f, 0.f, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f } };
    CHECK( map_look_angle( 22.5f, curve ) == Approx( .3125f ) );
    CHECK( map_look_angle( -200.f, curve ) == 2.f );
    CHECK( map_look_angle( 0.f, { 0.f, 1.f, {} } ) == 0.f );
    CHECK( map_look_angle( 10.f, { 0.f, 1.f, {} } ) == 1.f );

    auto resource = std::make_shared<model>();
    resource->nodes.resize( 3 );
    resource->nodes[0].rest_transform.translation[1] = 1.5f;
    resource->nodes[1].parent = 0;
    resource->nodes[2].parent = 0;
    resource->humanoid = { { "head", 0 }, { "leftEye", 1 }, { "rightEye", 2 } };
    resource->gaze.emplace();
    resource->gaze->horizontal_outer.output_scale = 120.f;
    expression_player expressions;
    facial_motion face;
    face.initialize( *resource, expressions, 42 );
    instance avatar( resource );
    const face_view looking{ vec3{ -12.f, 1.5f, -1.f }, false, true };
    face.apply( 100, looking, {}, false, avatar, expressions );
    face.apply( 200, looking, {}, false, avatar, expressions );
    const auto left = rotate_vector( avatar.pose()[1].rotation, { 0.f, 0.f, 1.f } );
    const auto right = rotate_vector( avatar.pose()[2].rotation, { 0.f, 0.f, 1.f } );
    CHECK( left[0] == Approx( .573576f ) );
    CHECK( right[0] > 0.f );
    CHECK( right[0] < .2f );
    face.apply( 300, { looking.target, false, false }, {}, false, avatar, expressions );
    CHECK( avatar.pose()[1].rotation == identity_rotation );
    CHECK( avatar.pose()[2].rotation == identity_rotation );
}

TEST_CASE( "VRM material uniforms preserve independent texture transforms and alpha", "[fp3d][vrm]" )
{
    using namespace fp3d_vrm;
    material value;
    value.alpha = alpha_mode::mask;
    value.alpha_cutoff = .25f;
    value.base_color = { .4f, .5f, .6f, .65f };
    value.base.texture = 2;
    value.base.scale = { 2.f, .5f };
    value.normal.texture = 3;
    value.normal.tex_coord = 2;
    value.normal.strength = .5f;
    value.emissive = { .1f, .3f, .2f };
    value.emissive_strength = 2.f;

    auto &toon = value.toon.emplace();
    toon.shade_color = { .2f, .3f, .1f };
    toon.shade_texture.texture = 0;
    toon.shade_texture.offset = { .5f, .1f };
    toon.shading_shift = -.1f;
    toon.shading_shift_texture.strength = .4f;
    toon.outline = outline_mode::screen;
    toon.outline_width = .0025f;
    toon.legacy_outline_distance = 4.f;
    toon.outline_width_texture.texture = 1;
    toon.uv_scroll = { .2f, .4f };
    toon.uv_rotation = -.6f;

    const auto gpu = make_gpu_material( value );
    CHECK( gpu.uniforms.base == value.base_color );
    CHECK( gpu.uniforms.rim_power_lift_cutoff_alpha[2] == value.alpha_cutoff );
    CHECK( gpu.uniforms.rim_power_lift_cutoff_alpha[3] == 1.f );
    CHECK( gpu.uniforms.emission_toony == vec4{ .2f, .6f, .4f, .9f } );
    CHECK( gpu.uniforms.shade_shift == vec4{ .2f, .3f, .1f, -.1f } );
    CHECK( gpu.uniforms.flags[0] == 1.f );
    CHECK( gpu.textures[base_slot] == 2 );
    CHECK( gpu.textures[shade_slot] == 0 );
    CHECK( gpu.textures[width_slot] == 1 );
    CHECK( gpu.uniforms.texture_transform[base_slot].offset_scale == vec4{ 0.f, 0.f, 2.f, .5f } );
    CHECK( gpu.uniforms.texture_transform[shade_slot].offset_scale == vec4{ .5f, .1f, 1.f, 1.f } );
    CHECK( gpu.uniforms.texture_transform[normal_slot].rotation_coord_strength_enabled ==
           vec4{ 0.f, 2.f, .5f, 1.f } );
    CHECK( gpu.uniforms.texture_transform[shift_slot].rotation_coord_strength_enabled[2] == 0.f );
    CHECK( gpu.uniforms.outline_mode_width_distance_pass == vec4{ 2.f, .0025f, 4.f, 0.f } );
    CHECK( gpu.uniforms.uv_scroll_rotation_time == vec4{ .2f, .4f, -.6f, 0.f } );
}
#endif

TEST_CASE( "VRM instances share resources and keep separate poses", "[fp3d][vrm]" )
{
    fp3d_vrm::model_manager models;
    REQUIRE( models.finish_selection( models.begin_selection(), model_with_pose( "a", 1.f ) ) );
    REQUIRE( models.active() );
    fp3d_vrm::model_manager previews;
    REQUIRE( previews.finish_selection( previews.begin_selection(), model_with_pose( "a", 1.f ) ) );
    REQUIRE( previews.active() );
    const auto &preview = *previews.active();
    models.active()->local_transform( 1 ).translation[1] = 2.f;
    CHECK( preview.resource() == models.active()->resource() );
    CHECK( preview.pose()[1].translation[1] == 1.f );
    CHECK( models.active()->pose()[1].translation[1] == 2.f );
    CHECK( preview.resource()->nodes[1].rest_transform.translation[1] == 1.f );

    REQUIRE( models.finish_selection( models.begin_selection(), model_with_pose( "a", 1.f ) ) );
    CHECK( models.active()->pose()[1].translation[1] == 2.f );
    REQUIRE( models.finish_selection( models.begin_selection(), model_with_pose( "b", 3.f ) ) );
    REQUIRE( models.finish_selection( models.begin_selection(), model_with_pose( "a", 1.f ) ) );
    CHECK( preview.resource() == models.active()->resource() );
    CHECK( models.active()->pose()[1].translation[1] == 1.f );
    models.active()->local_transform( 1 ).translation[1] = 4.f;
    models.active()->reset_pose();
    CHECK( models.active()->pose()[1].translation[1] == 1.f );
}

TEST_CASE( "VRM selection rejects stale results and releases unused models", "[fp3d][vrm]" )
{
    fp3d_vrm::model_manager models;
    const auto stale = models.begin_selection();
    const auto latest = models.begin_selection();
    CHECK_FALSE( models.finish_selection( stale, model_with_pose( "a", 1.f ) ) );
    REQUIRE( models.finish_selection( latest, model_with_pose( "b", 2.f ) ) );
    REQUIRE( models.active() );
    const std::weak_ptr<const fp3d_vrm::model> previous = models.active()->resource();

    const auto failing = models.begin_selection();
    CHECK_FALSE( previous.expired() );
    REQUIRE( models.finish_selection( failing, std::string( "Invalid VRM" ) ) );
    REQUIRE( models.active() );
    CHECK( previous.lock() == models.active()->resource() );
    CHECK( models.load_error() == "Invalid VRM" );

    const auto canceled = models.begin_selection();
    models.use_tiles();
    CHECK_FALSE( models.finish_selection( canceled, model_with_pose( "a", 1.f ) ) );
    CHECK( models.active() == nullptr );
    CHECK( previous.expired() );
    CHECK( models.load_error().empty() );
}

TEST_CASE( "VRM bind-pose transforms preserve scale, handedness and normals", "[fp3d][vrm]" )
{
    auto resource = model_with_pose( "legacy", 1 );
    resource.orientation_to_vrm1 = { 0, 1, 0, 0 };
    resource.node_order = { 0, 1 };
    resource.nodes[0].rest_transform.scale = { 2, 3, 4 };
    const auto world = fp3d_vrm::world_matrices( resource );
    const auto point = fp3d_vrm::transform_point( world[1], { 1, 0, 1 } );
    CHECK( point == fp3d_vrm::vec3{ -2, 3, -4 } );
    const auto normal = fp3d_vrm::transform_normal( world[1], { 1, 1, 0 } );
    CHECK( normal[0] == Approx( -.8320503f ) );
    CHECK( normal[1] == Approx( .5547002f ) );
}
