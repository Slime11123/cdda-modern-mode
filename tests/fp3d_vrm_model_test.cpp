#include "catch/catch.hpp"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numeric>

#include "fp3d_daily_activity.h"
#include "fp3d_held_tools.h"
#include "fp3d_melee_models.h"
#include "fp3d_vrm_animation.h"
#include "fp3d_vrm_loader.h"
#include "fp3d_vrm_model.h"
#include "fp3d_vrm_placement.h"
#include "fp3d_vrm_playback.h"
#include "fp3d_player_fade_visibility.h"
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
#include "fp3d_player_renderer.h"
#include "fp3d_mmd_actions.h"
#include "fp3d_compositor.h"
#include "options_helpers.h"
#include "fp3d_vrm_catalog.h"
#include "sdl_wrappers.h"
#include "path_info.h"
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

TEST_CASE( "held_tools_have_valid_geometry_and_known_grips", "[fp3d][view_hands]" )
{
    using namespace fp3d_held_tools;
    const auto verify = []( family expected, std::initializer_list<const char *> names ) {
        for( const auto *id : names ) {
            CAPTURE( id );
            fp3d_geometry::mesh mesh;
            REQUIRE( builder( mesh ).make( id ) == expected );
            REQUIRE_FALSE( mesh.indices.empty() );
            CHECK( mesh.indices.size() % 3 == 0 );
            CHECK( *std::max_element( mesh.indices.begin(), mesh.indices.end() ) < mesh.vertices.size() );
            CHECK( std::all_of( mesh.vertices.begin(), mesh.vertices.end(), []( const auto &v ) {
                return std::hypot( v.position[0], v.position[1], v.position[2] ) < 1.5f &&
                       std::abs( std::hypot( v.normal[0], v.normal[1], v.normal[2] ) - 1.f ) < .001f;
            } ) );
        }
    };
    verify( family::drill, { "corded_powerdrill", "cordless_drill", "cordless_impact_wrench" } );
    verify( family::wrench, { "wrench", "wrench_small", "wrench_large", "wrench_48", "lug_wrench",
                             "socket_wrench_set" } );
    verify( family::hammer, { "hammer", "hammer_bronze", "primitive_hammer", "makeshift_hammer",
                             "hammer_sledge", "hammer_sledge_short", "hammer_sledge_engineer", "hammer_sledge_heavy" } );
    verify( family::torch, { "welder", "welder_crude", "oxy_torch", "propane_torch" } );
    verify( family::bar, { "crowbar", "heavy_crowbar", "makeshift_crowbar", "exodii_prybar",
                          "halligan", "nail_puller_bronze" } );
    fp3d_geometry::mesh other;
    CHECK( builder( other ).make( "apple" ) == family::none );
    CHECK( other.vertices.empty() );
}

TEST_CASE( "melee_recipes_resolve_to_closed_grips_and_indexed_faces", "[fp3d][view_hands][melee_models]" )
{
    using namespace fp3d_held_tools;
    std::string_view previous;
    for( const auto &profile : melee_catalog ) {
        CAPTURE( std::string( profile.id ) );
        REQUIRE( previous < profile.id );
        previous = profile.id;
        REQUIRE( melee_recipe( profile.id ) == &profile );
        for( bool paired : { false, true } ) {
            fp3d_geometry::mesh mesh;
            const float span = melee_builder( mesh, profile, paired ).make();
            CHECK( ( span > .09f ) == paired );
            REQUIRE_FALSE( mesh.indices.empty() );
            CHECK( mesh.indices.size() % 3 == 0 );
            CHECK( *std::max_element( mesh.indices.begin(), mesh.indices.end() ) < mesh.vertices.size() );
            CHECK( std::all_of( mesh.vertices.begin(), mesh.vertices.end(), []( const auto &v ) {
                return std::hypot( v.position[0], v.position[1], v.position[2] ) < 4.5f &&
                       std::abs( std::hypot( v.normal[0], v.normal[1], v.normal[2] ) - 1.f ) < .001f;
            } ) );
        }
    }
    CHECK_FALSE( melee_recipe( "apple" ) );
    CHECK_FALSE( melee_recipe( "scar_h" ) );
    CHECK_FALSE( melee_recipe( "longbow" ) );
}

TEST_CASE( "Small idle avatars publish a shared pose at a limited rate", "[fp3d][vrm]" )
{
    fp3d_player_model::idle_pose_publication cadence;
    CHECK( cadence.ready( 100, 15.f, true ) );
    cadence.published( 100 );
    CHECK_FALSE( cadence.ready( 149, 15.f, true ) );
    CHECK( cadence.ready( 150, 15.f, true ) );
    cadence.published( 150 );
    CHECK( cadence.ready( 151, 40.f, true ) );
    cadence.published( 151 );
    CHECK( cadence.ready( 152, 15.f, true ) );
    cadence.published( 152 );
    CHECK( cadence.ready( 153, 15.f, false ) );
    cadence.published( 153 );
    CHECK( cadence.ready( 154, 0.f, true ) );
    CHECK( cadence.ready( 155, 15.f, true ) );
    cadence.published( 155 );
    CHECK( cadence.ready( 25, 15.f, true ) );
}

#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)
TEST_CASE( "Player close fade blends actual model pixels on D3D12", "[.][avatar_fade][vrm_gpu]" )
{
    const char *fixture = std::getenv( "CDDA_VRM_TEST_FADE_MODEL" );
    REQUIRE( fixture );
    // The first renderer in the process initializes the shared motion library.
    // Use the same fixture as the gameplay and hand tests when run together.
    const auto original_data = PATH_INFO::datadir();
    if( const char *data = std::getenv( "CDDA_VRM_TEST_ANIMATION_DATA" ) ) {
        PATH_INFO::set_datadir( data );
    }
    on_out_of_scope restore_data( [&]() { PATH_INFO::set_datadir( original_data ); } );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
    SDL_Window_Ptr window( SDL_CreateWindow( "Avatar fade QA", 128, 128, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    auto *device = SDL_GetGPURendererDevice( renderer.get() );
    REQUIRE( device );
    const std::string folder = "fade-test-" + std::to_string( SDL_GetPerformanceCounter() );
    const auto directory = std::filesystem::u8path( SDL_GetBasePath() ) / "playermodels" / folder;
    REQUIRE( std::filesystem::create_directories( directory ) );
    const auto model_path = directory / "fixture.vrm";
    on_out_of_scope remove_fixture( [&]() {
        std::error_code error;
        std::filesystem::remove( model_path, error );
        std::filesystem::remove( directory, error );
    } );
    REQUIRE( std::filesystem::copy_file( std::filesystem::u8path( fixture ), model_path ) );
    fp3d_player_model::player_renderer player( device );
    const Uint64 deadline = SDL_GetTicks() + 15000;
    while( SDL_GetTicks() < deadline &&
           !player.update( folder + "/fixture.vrm", {}, {}, {}, {}, { 1.f, false } ) ) {
        SDL_Delay( 5 );
    }
    INFO( player.load_error() );
    REQUIRE( player.selection_ready() );

    fp3d_gpu::scene_target target;
    REQUIRE( target.initialize( renderer.get(), 128, 128 ) );
    const auto matrix = fp3d_gpu_camera_math::clip_from_world( { 0.f, 0.f, 1.f,
                        0.f, player.rest_height() * .5f, player.rest_height() * 1.25f, 55.f } );
    REQUIRE( matrix );
    const auto render = [&]( float opacity, bool blend ) {
        auto *cmd = SDL_AcquireGPUCommandBuffer( device );
        REQUIRE( cmd );
        SDL_GPUColorTargetInfo color{};
        color.texture = target.native_color();
        color.clear_color = { 0.f, 0.f, 0.f, 1.f };
        color.load_op = SDL_GPU_LOADOP_CLEAR;
        color.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPUDepthStencilTargetInfo depth{};
        depth.texture = target.depth();
        depth.clear_depth = 1.f;
        depth.load_op = SDL_GPU_LOADOP_CLEAR;
        depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
        auto *pass = SDL_BeginGPURenderPass( cmd, &color, 1, &depth );
        REQUIRE( pass );
        REQUIRE( player.draw( cmd, pass, *matrix, {}, {}, {}, {}, false, {},
                              fp3d_gpu::scene_target::color_format(), false, opacity ) );
        if( blend ) {
            REQUIRE( player.draw( cmd, pass, *matrix, {}, {}, {}, {}, true, {},
                                  fp3d_gpu::scene_target::color_format(), false, opacity ) );
        }
        SDL_EndGPURenderPass( pass );
        REQUIRE( SDL_SubmitGPUCommandBuffer( cmd ) );
        REQUIRE( SDL_RenderTexture( renderer.get(), target.color(), nullptr, nullptr ) );
        SDL_Surface_Ptr pixels( SDL_RenderReadPixels( renderer.get(), nullptr ) );
        REQUIRE( pixels );
        SDL_Surface_Ptr rgba( SDL_ConvertSurface( pixels.get(), SDL_PIXELFORMAT_RGBA32 ) );
        REQUIRE( rgba );
        std::uint64_t sum = 0;
        for( int row = 0; row < rgba->h; ++row ) {
            const auto *bytes = static_cast<const Uint8 *>( rgba->pixels ) + row * rgba->pitch;
            for( int i = 0; i < rgba->w; ++i ) {
                sum += bytes[4 * i] + bytes[4 * i + 1] + bytes[4 * i + 2];
            }
        }
        return sum;
    };
    const auto normal = render( 1.f, true );
    const auto only_opaque_pass = render( .16f, false );
    const auto faded = render( .16f, true );
    CAPTURE( normal, only_opaque_pass, faded );
    CHECK( normal > 10000u );
    CHECK( only_opaque_pass == 0u );
    CHECK( faded > 1000u );
    CHECK( faded < normal * .75 );
}


TEST_CASE( "Local PMX models retain smooth movement and separate activity poses", "[.][mmd_motion_stability]" )
{
    namespace fs = std::filesystem;
    const char *models = std::getenv( "CDDA_PMX_TEST_MODELS" );
    const char *animations = std::getenv( "CDDA_PMX_TEST_ANIMATIONS" );
    REQUIRE( models );
    REQUIRE( animations );
    using namespace fp3d_vrm;
    using namespace fp3d_player_model;
    const auto animation_root = fs::u8path( animations );
    const auto read_clip = [&]( std::string_view name ) {
        std::ifstream file( animation_root / fs::u8path( name ), std::ios::binary );
        REQUIRE( file.good() );
        return std::string( std::istreambuf_iterator<char>( file ), std::istreambuf_iterator<char>() );
    };
    const auto source = load_player_animations( read_clip( animation_bundle_file ) );
    constexpr std::array shots{ activity_action::unarmed_punch, activity_action::pick_up_low,
                                activity_action::door_interact, activity_action::nod_yes };
    const auto shot_bank = [&]( activity_action action ) {
        const auto found = std::find_if( activity_banks.begin(), activity_banks.end(), [&]( const auto &bank ) {
            return action >= bank.first && action < bank.end;
        } );
        REQUIRE( found != activity_banks.end() );
        return static_cast<std::size_t>( found - activity_banks.begin() );
    };
    std::array<std::optional<activity_animation_bank>, activity_banks.size()> sources;
    for( const auto action : shots ) {
        const auto bank = shot_bank( action );
        sources[bank] = load_activity_animations( read_clip( activity_banks[bank].file ), bank );
    }
    fp3d_vrm::model_catalog catalog( fs::u8path( models ) );
    catalog.refresh();
    unsigned exercised = 0;
    for( const auto &[id, entry] : catalog.entries() ) {
        if( entry.format != format_version::pmx20 && entry.format != format_version::pmx21 ) {
            continue;
        }
        CAPTURE( id );
        const auto resource = load_pmx_model( catalog, id );
        REQUIRE( resource->pmx );
        REQUIRE( resource->humanoid.count( "spine" ) );
        auto before = *resource;
        before.pmx.reset();
        const auto baseline = retarget_player_animations( before, source );
        const auto fixed = std::make_shared<const retargeted_animations>(
                               retarget_player_animations( *resource, source ) );
        const auto &bones = resource->humanoid;
        const auto pitch = [&]( const retargeted_animations &bank, const retargeted_pose &frame ) {
            auto local = rest_pose( *resource );
            for( std::size_t i = 0; i < bank.nodes.size(); ++i ) {
                local[bank.nodes[i]].rotation = frame.rotations[i];
            }
            local[bank.hips].translation = frame.hips_translation;
            const auto world = world_matrices( *resource, &local );
            const auto &left = world[bones.at( "leftUpperLeg" )];
            const auto &right = world[bones.at( "rightUpperLeg" )];
            const auto &spine = world[bones.at( "spine" )];
            const auto neck = bones.find( "neck" );
            const auto &tip = world[neck == bones.end() ? bones.at( "head" ) : neck->second];
            const float x = left[12] - right[12];
            const float z = left[14] - right[14];
            return std::atan2( ( z * ( tip[12] - spine[12] ) - x * ( tip[14] - spine[14] ) ) /
                               std::hypot( x, z ), tip[13] - spine[13] ) * 180.f / 3.14159265f;
        };
        for( std::size_t i = 0; i < fixed->clips.size(); ++i ) {
            CAPTURE( i );
            const auto &clip = fixed->clips[i];
            const auto &old = baseline.clips[i];
            REQUIRE( clip.frames.size() == old.frames.size() );
            if( clip.loops ) {
                CHECK( clip.frames.front().hips_translation == clip.frames.back().hips_translation );
                CHECK( clip.frames.front().rotations == clip.frames.back().rotations );
            }
            if( i < 3 ) {
                const float limit = std::array{ 7.f, 11.f, 23.f }[i];
                const float raw = pitch( baseline, old.frames.front() );
                const float corrected = pitch( *fixed, clip.frames.front() );
                CAPTURE( raw, corrected );
                CHECK( std::isfinite( corrected ) );
                if( raw > limit + .1f && raw < limit + 30.f ) {
                    CHECK( corrected == Approx( limit ).margin( .16f ) );
                } else {
                    CHECK( corrected <= raw + .16f );
                }
            } else {
                CHECK( clip.frames.front().rotations == old.frames.front().rotations );
            }
        }
        retargeted_activities activities;
        for( const auto action : shots ) {
            const auto index = shot_bank( action );
            activities.banks[index] = retarget_activity_animations( *resource, *sources[index],
                                        activity_banks[index].first );
            const auto slot = static_cast<unsigned>( action ) -
                              static_cast<unsigned>( activity_banks[index].first );
            activities.durations[static_cast<unsigned>( action )] = activities.banks[index]->clips[slot].duration;
        }
        mmd_action_player player( resource, fixed, {} );
        activity_playback playback;
        const auto check_step = [&]( const vec4 &a, const vec4 &b ) {
            const auto angular_dot = std::abs( std::inner_product( a.begin(), a.end(), b.begin(), 0.f ) );
            CHECK( std::isfinite( angular_dot ) );
            CHECK( angular_dot > .88f ); // No near-instant 57+ degree snap of the visible torso.
        };
        unsigned tick = 0;
        const auto spine_node = bones.at( "spine" );
        auto previous = player.evaluate( animation_sample{ player_action::idle, 0.f } ).bones.at(
                            spine_node ).rotation;
        for( const auto action : shots ) {
            CAPTURE( static_cast<unsigned>( action ) );
            activity_input input;
            input.one_shot = activity_event{ action, tick + 1u };
            const unsigned length = static_cast<unsigned>(
                                        activities.durations[static_cast<unsigned>( action )] * 1000.f );
            REQUIRE( length > 0 );
            for( unsigned j = 0; j < length + 200; j += 16 ) {
                tick += 16;
                const auto layers = playback.update( tick, input, activities.durations, false );
                const auto &pose = player.evaluate( animation_sample{ player_action::idle, tick * .001f }, {},
                                                   tick, {}, &activities, layers );
                const auto rotation = pose.bones.at( spine_node ).rotation;
                check_step( previous, rotation );
                previous = rotation;
            }
        }
        ++exercised;
    }
    CHECK( exercised > 0 );
}

TEST_CASE( "Local PMX avatars render from head to feet on D3D12", "[.][mmd_upright_pixels]" )
{
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
    SDL_Window_Ptr window( SDL_CreateWindow( "PMX posture QA", 192, 192, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    auto *device = SDL_GetGPURendererDevice( renderer.get() );
    REQUIRE( device );
    const auto root = std::filesystem::u8path( SDL_GetBasePath() );
    REQUIRE( std::filesystem::is_regular_file( root / "playeranimations" / "player-actions.glb" ) );
    fp3d_vrm::model_catalog catalog( root / "playermodels" );
    catalog.refresh();
    unsigned exercised = 0;
    for( const auto &[id, entry] : catalog.entries() ) {
        if( entry.format != fp3d_vrm::format_version::pmx20 &&
            entry.format != fp3d_vrm::format_version::pmx21 ) {
            continue;
        }
        CAPTURE( id );
        fp3d_player_model::player_renderer player( device );
        const Uint64 deadline = SDL_GetTicks() + 25000;
        while( SDL_GetTicks() < deadline &&
               !player.update( id, {}, {}, {}, {}, { 1.f, false } ) ) {
            SDL_Delay( 8 );
        }
        INFO( player.load_error() );
        REQUIRE( player.selection_ready() );
        REQUIRE( player.iris_uses_native_materials() );
        REQUIRE( player.features().humanoid );
        // Model-specific animation compatibility is covered by the
        // shipped rig fixtures. Allow a rendering-only run on an arbitrary PMX.
        if( !std::getenv( "CDDA_PMX_TEST_RENDERING_ONLY" ) ) {
            CHECK( player.activity_available( fp3d_player_model::activity_action::nod_yes ) );
        }
        fp3d_gpu::scene_target target;
        REQUIRE( target.initialize( renderer.get(), 192, 192 ) );
        const float height = player.rest_height();
        const auto matrix = fp3d_gpu_camera_math::clip_from_world( { 0.f, 0.f, 1.f,
                            0.f, height * .5f, height * 1.20f, 55.f } );
        REQUIRE( matrix );
        auto *cmd = SDL_AcquireGPUCommandBuffer( device );
        REQUIRE( cmd );
        SDL_GPUColorTargetInfo color{};
        color.texture = target.native_color();
        color.clear_color = { 0.f, 0.f, 0.f, 1.f };
        color.load_op = SDL_GPU_LOADOP_CLEAR;
        color.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPUDepthStencilTargetInfo depth{};
        depth.texture = target.depth();
        depth.clear_depth = 1.f;
        depth.load_op = SDL_GPU_LOADOP_CLEAR;
        depth.store_op = SDL_GPU_STOREOP_STORE;
        auto *pass = SDL_BeginGPURenderPass( cmd, &color, 1, &depth );
        REQUIRE( pass );
        REQUIRE( player.draw( cmd, pass, *matrix, {}, {}, {}, {}, false ) );
        SDL_EndGPURenderPass( pass );
        REQUIRE( SDL_SubmitGPUCommandBuffer( cmd ) );
        REQUIRE( SDL_RenderTexture( renderer.get(), target.color(), nullptr, nullptr ) );
        SDL_Surface_Ptr pixels( SDL_RenderReadPixels( renderer.get(), nullptr ) );
        REQUIRE( pixels );
        SDL_Surface_Ptr rgba( SDL_ConvertSurface( pixels.get(), SDL_PIXELFORMAT_RGBA32 ) );
        REQUIRE( rgba );
        int first = rgba->h;
        int last = -1;
        unsigned count = 0;
        for( int y = 0; y < rgba->h; ++y ) {
            const auto *row = static_cast<const Uint8 *>( rgba->pixels ) + y * rgba->pitch;
            for( int x = 0; x < rgba->w; ++x ) {
                if( row[4 * x] || row[4 * x + 1] || row[4 * x + 2] ) {
                    first = std::min( first, y );
                    last = std::max( last, y );
                    ++count;
                }
            }
        }
        CAPTURE( first, last, count, height );
        CHECK( count > 500 );
        CHECK( first < rgba->h * .25f );
        CHECK( last > rgba->h * .75f );
        // Iris retains the exact opaque depth and restores authored color
        // after deferred, before its water and temporal post-processing.
        // A nearer depth plane must still occlude the entire native replay.
        const auto replay = [&]( bool blocked ) {
            auto *replay_cmd = SDL_AcquireGPUCommandBuffer( device );
            REQUIRE( replay_cmd );
            depth.load_op = blocked ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
            depth.clear_depth = 0.f;
            auto *replay_pass = SDL_BeginGPURenderPass( replay_cmd, &color, 1, &depth );
            REQUIRE( replay_pass );
            REQUIRE( player.draw( replay_cmd, replay_pass, *matrix, {}, {}, {}, {}, false, {},
                                  target.color_format(), false, 1.f, true ) );
            SDL_EndGPURenderPass( replay_pass );
            REQUIRE( SDL_SubmitGPUCommandBuffer( replay_cmd ) );
            REQUIRE( SDL_RenderTexture( renderer.get(), target.color(), nullptr, nullptr ) );
            SDL_Surface_Ptr result( SDL_RenderReadPixels( renderer.get(), nullptr ) );
            REQUIRE( result );
            return SDL_Surface_Ptr( SDL_ConvertSurface( result.get(), SDL_PIXELFORMAT_RGBA32 ) );
        };
        const auto restored = replay( false );
        REQUIRE( restored );
        SDL_GPUTextureCreateInfo hdr_info{};
        hdr_info.type = SDL_GPU_TEXTURETYPE_2D;
        hdr_info.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
        hdr_info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        hdr_info.width = rgba->w;
        hdr_info.height = rgba->h;
        hdr_info.layer_count_or_depth = hdr_info.num_levels = 1;
        auto *hdr = SDL_CreateGPUTexture( device, &hdr_info );
        REQUIRE( hdr );
        on_out_of_scope release_hdr( [&]() { SDL_ReleaseGPUTexture( device, hdr ); } );
        const unsigned hdr_bytes = hdr_info.width * hdr_info.height * 8;
        const SDL_GPUTransferBufferCreateInfo transfer{ SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD,
                                                       hdr_bytes, 0 };
        auto *readback = SDL_CreateGPUTransferBuffer( device, &transfer );
        REQUIRE( readback );
        on_out_of_scope release_readback( [&]() { SDL_ReleaseGPUTransferBuffer( device, readback ); } );
        auto *hdr_cmd = SDL_AcquireGPUCommandBuffer( device );
        REQUIRE( hdr_cmd );
        auto hdr_color = color;
        hdr_color.texture = hdr;
        auto *hdr_pass = SDL_BeginGPURenderPass( hdr_cmd, &hdr_color, 1, &depth );
        REQUIRE( hdr_pass );
        REQUIRE( player.draw( hdr_cmd, hdr_pass, *matrix, {}, {}, {}, {}, false, {},
                              hdr_info.format, false, 1.f, true, true ) );
        SDL_EndGPURenderPass( hdr_pass );
        auto *copy_hdr = SDL_BeginGPUCopyPass( hdr_cmd );
        REQUIRE( copy_hdr );
        SDL_GPUTextureRegion hdr_region{};
        hdr_region.texture = hdr;
        hdr_region.w = hdr_info.width;
        hdr_region.h = hdr_info.height;
        hdr_region.d = 1;
        const SDL_GPUTextureTransferInfo hdr_destination{ readback, 0, hdr_info.width, hdr_info.height };
        SDL_DownloadFromGPUTexture( copy_hdr, &hdr_region, &hdr_destination );
        SDL_EndGPUCopyPass( copy_hdr );
        auto *hdr_fence = SDL_SubmitGPUCommandBufferAndAcquireFence( hdr_cmd );
        REQUIRE( hdr_fence );
        REQUIRE( SDL_WaitForGPUFences( device, true, &hdr_fence, 1 ) );
        SDL_ReleaseGPUFence( device, hdr_fence );
        const auto *linear = static_cast<const Uint16 *>( SDL_MapGPUTransferBuffer( device, readback, false ) );
        REQUIRE( linear );
        unsigned compared = 0;
        unsigned matching_linear = 0;
        const auto half = []( Uint16 value ) {
            const int exponent = ( value >> 10 ) & 31;
            const float fraction = ( value & 1023 ) * ( 1.f / 1024.f );
            return exponent ? std::ldexp( 1.f + fraction, exponent - 15 ) : std::ldexp( fraction, -14 );
        };
        for( int y = 0; y < rgba->h; ++y ) {
            const auto *source = static_cast<const Uint8 *>( restored->pixels ) + y * restored->pitch;
            for( int x = 0; x < rgba->w; ++x ) {
                const unsigned j = 4 * ( y * rgba->w + x );
                for( unsigned channel = 0; channel < 3; ++channel ) {
                    const auto encoded = source[4 * x + channel];
                    if( encoded >= 45 && encoded <= 220 ) {
                        const float srgb = encoded / 255.f;
                        const float expected = std::pow( ( srgb + .055f ) / 1.055f, 2.4f );
                        ++compared;
                        matching_linear += std::abs( half( linear[j + channel] ) - expected ) < .013f;
                    }
                }
            }
        }
        SDL_UnmapGPUTransferBuffer( device, readback );
        CAPTURE( compared, matching_linear );
        CHECK( compared > 500 );
        CHECK( matching_linear >= compared * .97f );
        const auto blocked = replay( true );
        REQUIRE( blocked );
        unsigned restored_count = 0;
        unsigned blocked_count = 0;
        for( int y = 0; y < rgba->h; ++y ) {
            const auto *source = static_cast<const Uint8 *>( rgba->pixels ) + y * rgba->pitch;
            const auto *actual = static_cast<const Uint8 *>( restored->pixels ) + y * restored->pitch;
            const auto *occluded = static_cast<const Uint8 *>( blocked->pixels ) + y * blocked->pitch;
            for( int x = 0; x < rgba->w; ++x ) {
                const int at = x * 4;
                if( ( source[at] || source[at + 1] || source[at + 2] ) &&
                    std::memcmp( source + at, actual + at, 3 ) == 0 ) {
                    ++restored_count;
                }
                blocked_count += occluded[at] || occluded[at + 1] || occluded[at + 2];
            }
        }
        CAPTURE( restored_count, blocked_count );
        CHECK( restored_count >= count * .98f );
        CHECK( blocked_count == 0 );
        ++exercised;
    }
    CHECK( exercised > 0 );
}

TEST_CASE( "Reload animation follows activity progress and stops on cancellation",
           "[fp3d][vrm_reload_clock]" )
{
    using namespace fp3d_player_model;
    for( auto clip : { activity_action::reload, activity_action::long_reload, activity_action::bow_ready,
                       activity_action::crossbow_reload } ) {
        activity_playback playback;
        activity_durations durations{};
        durations[static_cast<unsigned>( clip )] = 2.5f;
        activity_input input;
        input.reload_clip = clip;
        input.reload_progress = .2f;
        auto sample = playback.update( 0, input, durations, false )[5];
        CHECK( sample.action == clip );
        CHECK( sample.time == Approx( .5f ) );
        CHECK( sample.weight == Approx( 1.f ) );
        CHECK( playback.update( 5000, input, durations, false )[5].time == Approx( .5f ) );
        input.reload_progress = .8f;
        CHECK( playback.update( 5010, input, durations, false )[5].time == Approx( 2.f ) );
        input.reload_progress.reset();
        CHECK( playback.update( 5020, input, durations, false )[5].weight == 0.f );
        input.reload_progress = .15f;
        CHECK( playback.update( 5030, input, durations, false )[5].time == Approx( .375f ) );
        input.reload_progress = 1.f;
        CHECK( playback.update( 5040, input, durations, false )[5].weight == 0.f );
        input.reload_progress.reset();
        CHECK( playback.update( 5050, input, durations, false )[5].weight == 0.f );
    }
}

TEST_CASE( "Real VRM gameplay deforms Iris vertices with the configured animation bundle",
           "[.][vrm_runtime_walk][vrm_runtime_punch][vrm_runtime_melee_variants][vrm_runtime_props]" )
{
    using namespace fp3d_player_model;
    const char *fixture = std::getenv( "CDDA_VRM_TEST_MODEL" );
    const char *data = std::getenv( "CDDA_VRM_TEST_ANIMATION_DATA" );
    REQUIRE( fixture );
    REQUIRE( data );
    const auto original_data = PATH_INFO::datadir();
    PATH_INFO::set_datadir( data );
    on_out_of_scope restore_data( [&]() { PATH_INFO::set_datadir( original_data ); } );
    REQUIRE( std::filesystem::is_regular_file( std::filesystem::u8path( PATH_INFO::datadir() ) /
             "playeranimations" / "player-actions.glb" ) );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
    SDL_Window_Ptr window( SDL_CreateWindow( "VRM walking QA", 64, 64, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    auto *device = SDL_GetGPURendererDevice( renderer.get() );
    REQUIRE( device );
    const auto base = std::filesystem::u8path( SDL_GetBasePath() );
    REQUIRE_FALSE( std::filesystem::is_regular_file( base / "playeranimations" / "player-actions.glb" ) );
    const std::string folder = "walk-test-" + std::to_string( SDL_GetPerformanceCounter() );
    const auto modeldir = base / "playermodels" / folder;
    REQUIRE( std::filesystem::create_directories( modeldir ) );
    const auto fixture_path = std::filesystem::u8path( fixture );
    const std::string fixture_name = fixture_path.extension() == ".pmx" ? "fixture.pmx" : "fixture.vrm";
    const auto path = modeldir / fixture_name;
    on_out_of_scope remove_fixture( [&]() {
        std::error_code err;
        std::filesystem::remove( path, err );
        std::filesystem::remove( modeldir, err );
    } );
    REQUIRE( std::filesystem::copy_file( fixture_path, path ) );
    player_renderer player( device );
    const auto id = folder + "/" + fixture_name;
    face_view face;
    face.auto_blink = false;
    face.eye_tracking = false;
    constexpr player_display display{ 1.f, false };
    const auto deadline = SDL_GetTicks() + 25000;
    while( SDL_GetTicks() < deadline && !player.update( id, {}, face, {}, {}, display ) ) {
        SDL_Delay( 8 );
    }
    INFO( player.load_error() );
    REQUIRE( player.selection_ready() );
    REQUIRE( player.activity_available( activity_action::nod_yes ) );
    for( unsigned index = static_cast<unsigned>( activity_action::throw_item );
         index < static_cast<unsigned>( activity_action::count ); ++index ) {
        CAPTURE( activity_clips[index].name );
        CHECK( player.activity_available( static_cast<activity_action>( index ) ) );
    }
    const auto capture_pose = [&]() {
        auto *cmd = SDL_AcquireGPUCommandBuffer( device );
        REQUIRE( cmd );
        REQUIRE( player.prepare_iris_geometry( cmd, {}, 240 ) );
        const auto draws = player.iris_draws();
        REQUIRE_FALSE( draws.empty() );
        const auto &geometry = draws.front().geometry;
        REQUIRE( geometry.vertex_override );
        const auto bytes = static_cast<Uint32>( geometry.vertex_override_bytes );
        REQUIRE( bytes > 0 );
        SDL_GPUTransferBufferCreateInfo info{ SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, bytes, 0 };
        auto *transfer = SDL_CreateGPUTransferBuffer( device, &info );
        REQUIRE( transfer );
        on_out_of_scope release( [&]() { SDL_ReleaseGPUTransferBuffer( device, transfer ); } );
        auto *copy = SDL_BeginGPUCopyPass( cmd );
        REQUIRE( copy );
        const SDL_GPUBufferRegion source{ geometry.vertex_override, 0, bytes };
        const SDL_GPUTransferBufferLocation sink{ transfer, 0 };
        SDL_DownloadFromGPUBuffer( copy, &source, &sink );
        SDL_EndGPUCopyPass( copy );
        auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence( cmd );
        REQUIRE( fence );
        REQUIRE( SDL_WaitForGPUFences( device, true, &fence, 1 ) );
        SDL_ReleaseGPUFence( device, fence );
        player.iris_geometry_submitted();
        const auto *mapped = static_cast<const float *>( SDL_MapGPUTransferBuffer( device, transfer, false ) );
        REQUIRE( mapped );
        std::vector<float> result( mapped, mapped + bytes / sizeof( float ) );
        SDL_UnmapGPUTransferBuffer( device, transfer );
        return result;
    };
    const auto idle = capture_pose();
    locomotion_input walk;
    walk.step = successful_step{ SDL_GetTicks(), player_action::walk, { 0.f, 1.f } };
    for( int i = 0; i < 6; ++i ) {
        SDL_Delay( 40 );
        REQUIRE( player.update( id, walk, face, {}, {}, display ) );
    }
    const auto walked = capture_pose();
    REQUIRE( idle.size() == walked.size() );
    unsigned moving_vertices = 0;
    // Native Iris vertex records are 48 bytes; compare only position.
    for( std::size_t i = 0; i + 2 < idle.size(); i += 12 ) {
        if( std::abs( idle[i] - walked[i] ) + std::abs( idle[i + 1] - walked[i + 1] ) +
            std::abs( idle[i + 2] - walked[i + 2] ) > .01f ) {
            ++moving_vertices;
        }
    }
    CHECK( moving_vertices > 100 );

    // The same live avatar must retarget the real one-shot, not only load its file.
    REQUIRE( player.activity_available( activity_action::unarmed_punch ) );
    SDL_Delay( 450 );
    for( int i = 0; i < 4; ++i ) {
        SDL_Delay( 40 );
        REQUIRE( player.update( id, {}, face, {}, {}, display ) );
    }
    const auto idle_before_punch = capture_pose();
    locomotion_input punching;
    punching.activities.one_shot = activity_event{ activity_action::unarmed_punch, 1 };
    for( int i = 0; i < 6; ++i ) {
        SDL_Delay( 40 );
        REQUIRE( player.update( id, punching, face, {}, {}, display ) );
    }
    const auto punched = capture_pose();
    REQUIRE( punched.size() == idle_before_punch.size() );
    unsigned punching_vertices = 0;
    for( std::size_t i = 0; i + 2 < punched.size(); i += 12 ) {
        if( std::abs( punched[i] - idle_before_punch[i] ) +
            std::abs( punched[i + 1] - idle_before_punch[i + 1] ) +
            std::abs( punched[i + 2] - idle_before_punch[i + 2] ) > .03f ) {
            ++punching_vertices;
        }
    }
    CAPTURE( punching_vertices );
    CHECK( punching_vertices > 100 );

    const auto changed_vertices = []( const std::vector<float> &a, const std::vector<float> &b ) {
        REQUIRE( a.size() == b.size() );
        unsigned changed = 0;
        for( std::size_t i = 0; i + 2 < a.size(); i += 12 ) {
            changed += std::abs( a[i] - b[i] ) + std::abs( a[i + 1] - b[i + 1] ) +
                       std::abs( a[i + 2] - b[i + 2] ) > .03f;
        }
        return changed;
    };
    std::vector<std::vector<float>> weapon_poses;
    std::uint64_t sequence = 1;
    for( const auto action : { activity_action::melee_stab, activity_action::melee_blunt,
                               activity_action::melee_thrust } ) {
        CAPTURE( activity_clips[static_cast<unsigned>( action )].name );
        REQUIRE( player.activity_available( action ) );
        SDL_Delay( 1100 );
        REQUIRE( player.update( id, {}, face, {}, {}, display ) );
        const auto before = capture_pose();
        locomotion_input motion;
        motion.activities.one_shot = activity_event{ action, ++sequence };
        for( int i = 0; i < 8; ++i ) {
            SDL_Delay( 40 );
            REQUIRE( player.update( id, motion, face, {}, {}, display ) );
        }
        auto after = capture_pose();
        CHECK( changed_vertices( before, after ) > 100 );
        for( const auto &other : weapon_poses ) {
            CHECK( changed_vertices( other, after ) > 100 );
        }
        weapon_poses.push_back( std::move( after ) );
    }
    for( const char *item : { "glock_19", "ak47", "compbow", "scar_h" } ) {
        CAPTURE( item );
        player.select_held_item( item );
        player.reset_playback();
        locomotion_input motion;
        fp3d_geometry::mesh last;
        std::size_t idle_count = 0;
        std::size_t hidden_count = 0;
        const bool detachable = std::string_view( item ) != "compbow";
        for( int phase = 0; phase < 10; ++phase ) {
            CAPTURE( phase );
            if( phase == 1 ) {
                motion.activities.upper_body = activity_action::aim;
            } else if( phase == 2 ) {
                motion.activities.one_shot = activity_event{ activity_action::fire, ++sequence };
            } else if( phase == 3 ) {
                motion.activities.one_shot.reset();
                motion.activities.magazine = detachable ? magazine_change::swap : magazine_change::none;
                motion.activities.reload_progress = .45f;
            } else if( phase == 4 || phase == 9 ) {
                motion.activities.reload_progress.reset();
                motion.activities.magazine = magazine_change::none;
            } else if( phase >= 5 ) {
                motion.activities.magazine = !detachable || phase == 8 ? magazine_change::none :
                                             phase == 7 ? magazine_change::insert : magazine_change::swap;
                motion.activities.reload_progress = phase == 5 ? .32f : phase == 6 ? .67f :
                                                    phase == 7 ? .2f : .45f;
            }
            for( int i = 0; i < ( phase < 5 ? 6 : 2 ); ++i ) {
                SDL_Delay( 40 );
                REQUIRE( player.update( id, motion, face, {}, {}, display ) );
            }
            fp3d_geometry::mesh prop;
            player.append_held_mesh( prop );
            REQUIRE_FALSE( prop.vertices.empty() );
            REQUIRE_FALSE( prop.indices.empty() );
            if( phase == 0 ) {
                idle_count = prop.indices.size();
            }
            if( detachable && phase == 3 ) {
                hidden_count = prop.indices.size();
                CHECK( hidden_count < idle_count );
            } else if( detachable && phase == 7 ) {
                CHECK( prop.indices.size() == hidden_count );
            } else if( detachable && ( phase == 5 || phase == 6 ) ) {
                CHECK( prop.indices.size() >= idle_count );
            } else {
                CHECK( prop.indices.size() == idle_count );
            }
            CHECK( *std::max_element( prop.indices.begin(), prop.indices.end() ) < prop.vertices.size() );
            CHECK( std::all_of( prop.vertices.begin(), prop.vertices.end(), []( const auto &v ) {
                return std::all_of( v.position.begin(), v.position.end(), []( float x ) {
                    return std::isfinite( x ) && std::abs( x ) < 5.f;
                } );
            } ) );
            if( phase > 0 && phase < 5 ) {
                CHECK( last.vertices.front().position != prop.vertices.front().position );
            }
            const bool two_handed = std::string_view( item ) == "scar_h" || std::string_view( item ) == "ak47";
            if( two_handed && ( phase <= 2 || phase == 4 ) ) {
                const auto left = player.hand_attachment( avatar_hand::left );
                const auto right = player.hand_attachment( avatar_hand::right );
                REQUIRE( left );
                REQUIRE( right );
                const float vertical = ( *left )[13] - ( *right )[13];
                const float forward = ( *right )[14] - ( *left )[14];
                CAPTURE( vertical, forward );
                CHECK( ( *right )[12] > .08f );
                CHECK( forward > .12f );
                if( std::string_view( item ) == "scar_h" && ( phase == 1 || phase == 4 ) ) {
                    CHECK( std::abs( vertical - .054f ) < .025f );
                    CHECK( std::abs( forward - .228f ) < .045f );
                }
            }
            if( std::getenv( "CDDA_VRM_TEST_DUMP_PROPS" ) ) {
                const auto body = capture_pose();
                const auto file = std::string( "pose-" ) + item + "-" + std::to_string( phase );
                std::ofstream dump( file + ".bin", std::ios::binary );
                for( std::size_t i = 0; i + 2 < body.size(); i += 12 ) {
                    dump.write( reinterpret_cast<const char *>( &body[i] ), 3 * sizeof( float ) );
                }
                std::ofstream geometry( file + ".mesh", std::ios::binary );
                for( const auto &v : prop.vertices ) {
                    geometry.write( reinterpret_cast<const char *>( v.position.data() ), 3 * sizeof( float ) );
                }
                for( auto hand : { avatar_hand::left, avatar_hand::right } ) {
                    const auto attachment = player.hand_attachment( hand );
                    REQUIRE( attachment );
                    geometry.write( reinterpret_cast<const char *>( attachment->data() ), 16 * sizeof( float ) );
                }
            }
            last = std::move( prop );
        }
    }
    for( const char *item : { "crossbow", "hand_crossbow", "rep_crossbow", "bullet_crossbow",
                              "compcrossbow", "compositecrossbow", "huge_crossbow" } ) {
        CAPTURE( item );
        player.select_held_item( item );
        player.reset_playback();
        locomotion_input loading;
        const auto wrist_height = [&]( float progress ) {
            loading.activities.reload_progress = progress;
            REQUIRE( player.update( id, loading, face, {}, {}, display ) );
            const auto wrist = player.hand_attachment( avatar_hand::left );
            REQUIRE( wrist );
            return ( *wrist )[13];
        };
        // The original upper-body track has a distinct high reach at sample 42.
        const float low = wrist_height( .25f );
        const float high = wrist_height( .65f );
        CAPTURE( low, high );
        CHECK( high > low + .18f );
        CHECK( wrist_height( .94f ) < high - .12f );
    }
    for( const char *item : { "scar_h", "glock_19" } ) {
        CAPTURE( item );
        player.select_held_item( item );
        player.reset_playback();
        locomotion_input aiming;
        aiming.activities.upper_body = activity_action::aim;
        for( int i = 0; i < 6; ++i ) {
            SDL_Delay( 40 );
            REQUIRE( player.update( id, aiming, face, {}, {}, display ) );
        }
        fp3d_geometry::mesh level;
        player.append_held_mesh( level );
        REQUIRE_FALSE( level.vertices.empty() );
        const auto ends = std::minmax_element( level.vertices.begin(), level.vertices.end(),
        []( const auto &a, const auto &b ) {
            return a.position[2] < b.position[2];
        } );
        const auto front = ends.first - level.vertices.begin();
        const auto back = ends.second - level.vertices.begin();
        const float span = ends.second->position[2] - ends.first->position[2];
        const float rise = ends.first->position[1] - ends.second->position[1];
        REQUIRE( span > .1f );
        for( const float pitch : { 25.f, -20.f, 3.f, 0.f } ) {
            CAPTURE( pitch );
            placement_frame camera;
            camera.view_pitch = pitch;
            camera.heading = 32.f;
            REQUIRE( player.update( id, aiming, face, {}, camera, display ) );
            fp3d_geometry::mesh tilted;
            player.append_held_mesh( tilted );
            REQUIRE( tilted.vertices.size() == level.vertices.size() );
            const float angle = pitch * .01745329252f;
            const float dy = tilted.vertices[front].position[1] - tilted.vertices[back].position[1];
            CHECK( dy == Approx( rise * std::cos( angle ) - span * std::sin( angle ) ).margin( .002f ) );
        }
    }
    for( const char *item : { "unmapped_prop", "" } ) {
        player.select_held_item( "compbow" );
        player.select_held_item( item );
        fp3d_geometry::mesh prop;
        player.append_held_mesh( prop );
        CHECK( prop.vertices.empty() );
        CHECK( prop.indices.empty() );
    }
}

TEST_CASE( "Iris geometry requires a successful submission before reuse",
           "[.][vrm_gpu][vrm_iris_material_route]" )
{
    const char *fixture = std::getenv( "CDDA_VRM_TEST_MODEL" );
    REQUIRE( fixture );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
    SDL_Window_Ptr window( SDL_CreateWindow( "Iris player geometry QA", 64, 64, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    auto *device = SDL_GetGPURendererDevice( renderer.get() );
    REQUIRE( device );
    const std::string folder = "iris-geometry-test-" + std::to_string( SDL_GetPerformanceCounter() );
    const auto directory = std::filesystem::u8path( SDL_GetBasePath() ) / "playermodels" / folder;
    REQUIRE( std::filesystem::create_directories( directory ) );
    const auto path = directory / "fixture.vrm";
    on_out_of_scope remove_fixture( [&]() {
        std::error_code error;
        std::filesystem::remove( path, error );
        std::filesystem::remove( directory, error );
    } );
    REQUIRE( std::filesystem::copy_file( std::filesystem::u8path( fixture ), path ) );
    fp3d_player_model::player_renderer player( device );
    const Uint64 deadline = SDL_GetTicks() + 15000;
    while( SDL_GetTicks() < deadline && !player.update( folder + "/fixture.vrm", {}, {}, {}, {} ) ) {
        SDL_Delay( 5 );
    }
    INFO( player.load_error() );
    REQUIRE( player.selection_ready() );
    if( const auto *native = std::getenv( "CDDA_VRM_TEST_NATIVE_MATERIALS" ) ) {
        REQUIRE( ( std::string_view( native ) == "0" || std::string_view( native ) == "1" ) );
        CHECK( player.iris_uses_native_materials() == ( native[0] == '1' ) );
    }
    // Native-color avatars must retain their Iris shadow geometry.
    const auto prepare = [&]( const fp3d_player_model::vec3 &position, Uint32 light ) {
        auto *cmd = SDL_AcquireGPUCommandBuffer( device );
        REQUIRE( cmd );
        REQUIRE( player.prepare_iris_geometry( cmd, position, light ) );
        return cmd;
    };
    const auto submit = [&]( const fp3d_player_model::vec3 &position, Uint32 light ) {
        REQUIRE( SDL_SubmitGPUCommandBuffer( prepare( position, light ) ) );
        player.iris_geometry_submitted();
    };

    REQUIRE( SDL_CancelGPUCommandBuffer( prepare( {}, 240 ) ) );
    CHECK( player.frame_stamp().iris_geometry_builds == 0 );
    submit( {}, 240 );
    CHECK( player.frame_stamp().iris_geometry_builds == 1 );
    submit( {}, 240 );
    CHECK( player.frame_stamp().iris_geometry_reuses == 1 );
    REQUIRE( SDL_CancelGPUCommandBuffer( prepare( { 0.f, 1.f, 0.f }, 240 ) ) );
    submit( {}, 240 );
    CHECK( player.frame_stamp().iris_geometry_builds == 2 );
    CHECK( player.frame_stamp().iris_geometry_reuses == 1 );
    submit( {}, 241 );
    CHECK( player.frame_stamp().iris_geometry_builds == 2 );
    CHECK( player.frame_stamp().iris_geometry_reuses == 2 );
    REQUIRE( SDL_CancelGPUCommandBuffer( prepare( {}, 242 ) ) );
    submit( {}, 241 );
    CHECK( player.frame_stamp().iris_geometry_builds == 3 );
    submit( { 1.25f, 0.f, -2.5f }, 241 );
    CHECK( player.frame_stamp().iris_geometry_builds == 3 );
    CHECK( player.frame_stamp().iris_geometry_reuses == 3 );
    const auto translated = player.iris_draws();
    REQUIRE_FALSE( translated.empty() );
    CHECK( translated.front().anchor == fp3d_player_model::vec3{ 1.25f, 0.f, -2.5f } );

    constexpr Uint32 profile = 0x20e97831u; // feet 0x78, torso 0x31, head 0xe9
    constexpr float base_y = -3.25f;
    submit( { 0.f, base_y, 0.f }, 240 );
    const auto builds = player.frame_stamp().iris_geometry_builds;
    const auto reuses = player.frame_stamp().iris_geometry_reuses;
    auto *cmd = prepare( { 0.f, base_y, 0.f }, profile );
    const auto draws = player.iris_draws();
    REQUIRE_FALSE( draws.empty() );
    const auto &instance = draws.front().geometry;
    REQUIRE( instance.instance_light );
    SDL_GPUTransferBufferCreateInfo transfer{};
    transfer.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    transfer.size = 2 * sizeof( Uint32 );
    SDL_GPUTransferBuffer *readback = SDL_CreateGPUTransferBuffer( device, &transfer );
    REQUIRE( readback );
    on_out_of_scope release_readback( [&]() { SDL_ReleaseGPUTransferBuffer( device, readback ); } );
    auto *copy = SDL_BeginGPUCopyPass( cmd );
    REQUIRE( copy );
    const SDL_GPUBufferRegion source{ instance.instance_light, instance.first_instance * 8, transfer.size };
    const SDL_GPUTransferBufferLocation destination{ readback, 0 };
    SDL_DownloadFromGPUBuffer( copy, &source, &destination );
    SDL_EndGPUCopyPass( copy );
    auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence( cmd );
    REQUIRE( fence );
    REQUIRE( SDL_WaitForGPUFences( device, true, &fence, 1 ) );
    SDL_ReleaseGPUFence( device, fence );
    player.iris_geometry_submitted();
    CHECK( player.frame_stamp().iris_geometry_builds == builds );
    CHECK( player.frame_stamp().iris_geometry_reuses == reuses + 1 );
    const auto *words = static_cast<const Uint32 *>( SDL_MapGPUTransferBuffer( device, readback, false ) );
    REQUIRE( words );
    CHECK( ( words[0] & 0xe0ffffffu ) == profile );
    CHECK( ( ( words[0] >> 24 ) & 31u ) >= 1 );
    float decoded_y = 0.f;
    std::memcpy( &decoded_y, &words[1], sizeof( decoded_y ) );
    CHECK( decoded_y == base_y );
    SDL_UnmapGPUTransferBuffer( device, readback );
    if( std::getenv( "CDDA_VRM_TEST_EXPECT_LOD" ) ) {
        const auto set_screen_height = [&]( float pixels ) {
            fp3d_player_model::player_display display;
            display.pixels_per_meter = pixels / player.rest_height();
            REQUIRE( player.update( folder + "/fixture.vrm", {}, {}, {}, {}, display ) );
            std::uint64_t faces = 0;
            for( const bool blended : { false, true } ) {
                for( const auto &draw : player.iris_draws( blended ) ) {
                    faces += ( draw.distant_color && draw.distant_count ? draw.distant_count :
                               draw.geometry.index_count ) / 3;
                }
            }
            return faces;
        };
        const auto close = set_screen_height( 120.f );
        const auto far = set_screen_height( 60.f );
        CHECK( set_screen_height( 76.f ) == far );
        CHECK( set_screen_height( 96.f ) == close );
        CHECK( set_screen_height( 76.f ) == close );
        CHECK( far < close );
        std::uint64_t shadow_triangles = 0;
        for( const bool blended : { false, true } ) {
            for( const auto &draw : player.iris_draws( blended ) ) {
                shadow_triangles += ( draw.distant_count ? draw.distant_count : draw.geometry.index_count ) / 3;
            }
        }
        CHECK( shadow_triangles == far );
        WARN( "DeepSeek triangles: close=" << close << ", reduced="
              << far << ", shadow=" << shadow_triangles );
    }
    REQUIRE( SDL_WaitForGPUIdle( device ) );
}
TEST_CASE( "Player preview presents completed rotating frames on D3D12",
           "[.][vrm_gpu][vrm_preview_drag]" )
{
    const char *fixture = std::getenv( "CDDA_VRM_TEST_MODEL" );
    REQUIRE( fixture );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
    SDL_Window_Ptr window( SDL_CreateWindow( "Player preview QA", 192, 192, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );

    const std::string folder = "preview-drag-test-" + std::to_string( SDL_GetPerformanceCounter() );
    const auto directory = std::filesystem::u8path( SDL_GetBasePath() ) / "playermodels" / folder;
    REQUIRE( std::filesystem::create_directories( directory ) );
    const auto path = directory / "fixture.vrm";
    on_out_of_scope remove_fixture( [&]() {
        std::error_code error;
        std::filesystem::remove( path, error );
        std::filesystem::remove( directory, error );
    } );
    REQUIRE( std::filesystem::copy_file( std::filesystem::u8path( fixture ), path ) );
    override_option selected( "FP3D_PLAYER_VRM", folder + "/fixture.vrm" );
    fp3d_compositor::attach( renderer.get(), window.get() );
    on_out_of_scope detach( []() { fp3d_compositor::release(); } );
    const auto action = fp3d_player_model::player_action::idle;
    const Uint64 deadline = SDL_GetTicks() + 20000;
    fp3d_compositor::player_preview_frame preview;
    while( SDL_GetTicks() < deadline ) {
        preview = fp3d_compositor::player_model_preview( 160, action, 0.f, 1.f );
        if( preview.image ) {
            break;
        }
        SDL_Delay( 4 );
    }
    INFO( preview.error );
    REQUIRE( preview.image );
    SDL_Texture *initial = preview.image;
    const auto hash_image = [&]( SDL_Texture *texture ) {
        REQUIRE( SDL_RenderTexture( renderer.get(), texture, nullptr, nullptr ) );
        SDL_Surface_Ptr rendered( SDL_RenderReadPixels( renderer.get(), nullptr ) );
        REQUIRE( rendered );
        std::uint64_t hash = 1469598103934665603ull;
        for( int y = 0; y < rendered->h; y += 5 ) {
            for( int x = 0; x < rendered->w; x += 5 ) {
                Uint8 r = 0, g = 0, b = 0, a = 0;
                REQUIRE( SDL_ReadSurfacePixel( rendered.get(), x, y, &r, &g, &b, &a ) );
                hash = ( hash ^ ( r | ( unsigned( g ) << 8 ) | ( unsigned( b ) << 16 ) ) ) *
                       1099511628211ull;
            }
        }
        return hash;
    };
    const auto initial_pixels = hash_image( initial );
    bool swapped = false;
    SDL_Texture *last = initial;
    for( int i = 0; i < 24; ++i ) {
        const auto response = fp3d_compositor::player_model_preview( 160, action, i * 5.f, 1.f );
        REQUIRE( response.image );
        swapped |= response.image != initial;
        last = response.image;
        SDL_Delay( 5 );
    }
    CHECK( swapped );
    CHECK( hash_image( last ) != initial_pixels );
}
#endif

TEST_CASE( "Near-camera fade masks facial draws but preserves hair and clothing",
           "[avatar_fade][vrm][mmd]" )
{
    using fp3d_player_model::hide_facial_geometry_during_fade;
    // VRM nodes with multiple primitives and unnamed/reused materials.
    CHECK( hide_facial_geometry_during_fade( "Face", "材质.002" ) );
    CHECK( hide_facial_geometry_during_fade( "Face.009", "eye" ) );
    CHECK( hide_facial_geometry_during_fade( "eyebrow", "hair.003" ) );
    CHECK( hide_facial_geometry_during_fade( "Scene", "N00_000_00_Face_00_SKIN" ) );
    CHECK( hide_facial_geometry_during_fade( "RootMesh", "MouthInner" ) );
    CHECK_FALSE( hide_facial_geometry_during_fade( "Face.009", "hair.001" ) );
    CHECK_FALSE( hide_facial_geometry_during_fade( "Face.009", "FaceMask" ) );
    CHECK_FALSE( hide_facial_geometry_during_fade( "Head", "HairBand" ) );
    CHECK_FALSE( hide_facial_geometry_during_fade( "head", "dress2" ) );
    // MMD groups ranges by material even if all primitives share one rigid node.
    CHECK( hide_facial_geometry_during_fade( "pmx", "顔" ) );
    CHECK( hide_facial_geometry_during_fade( "pmx", "瞳孔" ) );
    CHECK( hide_facial_geometry_during_fade( "pmx", "まつ毛" ) );
    CHECK_FALSE( hide_facial_geometry_during_fade( "pmx", "前髪" ) );
    CHECK_FALSE( hide_facial_geometry_during_fade( "pmx", "肌" ) );
    CHECK_FALSE( hide_facial_geometry_during_fade( "pmx", "脸部口罩" ) );
    CHECK( hide_facial_geometry_during_fade( "Body merged mesh", "Eye.L" ) );
    CHECK_FALSE( hide_facial_geometry_during_fade( "Body merged mesh", "SharedSkin" ) );
    CHECK_FALSE( hide_facial_geometry_during_fade( "FaceBodyMerged", "FaceBody" ) );
}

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

TEST_CASE( "respawn releases only the revived player's held 3D death pose",
           "[fp3d][vrm][realtime_respawn_pose]" )
{
    using namespace fp3d_vrm;
    retargeted_animations library;
    for( auto &clip : library.clips ) {
        clip.duration = 1.f;
    }
    player_playback local, other;
    locomotion_input motion, peer;
    int resets = 0;
    const auto reset = [&] {
        ++resets;
        local = player_playback{};
    };
    for( std::uint64_t start : { 100u, 2000u } ) {
        motion.death = start;
        motion.step = successful_step{ start, player_action::run };
        REQUIRE( local.update( start, motion, library ).sample.action == player_action::death );
        if( !peer.death ) {
            peer.death = start;
            REQUIRE( other.update( start, peer, library ).sample.action == player_action::death );
        }
        const auto end = local.update( start + 1100, motion, library );
        REQUIRE( end.sample.action == player_action::death );
        CHECK( end.sample.time == 1.f );

        const int before = resets;
        motion.finish_death( reset );
        CHECK( resets == before + 1 );
        CHECK_FALSE( motion.death );
        CHECK_FALSE( motion.step );
        CHECK( local.update( start + 1110, motion, library ).sample.action == player_action::idle );
        motion.step = successful_step{ start + 1120, player_action::walk };
        motion.finish_death( reset ); // Duplicate confirmation must not interrupt new input.
        CHECK( resets == before + 1 );
        CHECK( local.update( start + 1120, motion, library ).sample.action == player_action::walk );
        CHECK( other.update( start + 1120, peer, library ).sample.action == player_action::death );
    }
}

TEST_CASE( "Overhead attacks face the world target even after a delayed first frame",
           "[fp3d][vrm][overhead_melee_facing]" )
{
    fp3d_vrm::overhead_melee_facing facing;
    CHECK_FALSE( facing.sample( true, 0 ) );
    CHECK_FALSE( facing.queue( { 0.f, 1.4f, 0.f }, 0 ) );
    REQUIRE( facing.queue( { -1.f, 1.4f, 1.f }, 100 ) );
    CHECK_FALSE( facing.sample( false, 100 ) );
    const auto southwest = facing.sample( true, 1000 );
    REQUIRE( southwest );
    CHECK( southwest->heading == Approx( -135.f ) );
    CHECK( southwest->target == ( fp3d_vrm::vec3{ -1.f, 1.4f, 1.f } ) );
    facing.presented( 1000 );
    CHECK( facing.sample( true, 1750 ) );
    facing.presented( 1750 );
    CHECK_FALSE( facing.sample( true, 1800 ) );

    REQUIRE( facing.queue( { 2.f, 1.4f, 0.f }, 1800 ) );
    REQUIRE( facing.sample( true, 1800 ) );
    CHECK( facing.sample( true, 1800 )->heading == Approx( 90.f ) );
    REQUIRE( facing.queue( { 0.f, 1.4f, -1.f }, 1900 ) );
    REQUIRE( facing.sample( true, 1900 ) );
    CHECK( facing.sample( true, 1900 )->heading == Approx( 0.f ) );
    CHECK_FALSE( facing.sample( true, 3100 ) );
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

TEST_CASE( "Native daily activities select their player motion", "[fp3d][vrm][daily_activity]" )
{
    using namespace fp3d_player_model;
    CHECK( daily_activity( "ACT_FIRSTAID", false ) == activity_action::bandage );
    CHECK( daily_activity( "ACT_READ", false ) == activity_action::read );
    CHECK( daily_activity( "ACT_VEHICLE", false ) == activity_action::standing_work );
    CHECK( daily_activity( "ACT_VEHICLE", true ) == activity_action::kneeling_work );
    CHECK( daily_activity( "ACT_LOCKPICK", false ) == activity_action::lockpick );
    CHECK( daily_activity( "ACT_PRYING", false ) == activity_action::pry );
    CHECK( daily_activity( "ACT_FISH", false ) == activity_action::fish );
    CHECK( daily_activity( "ACT_START_FIRE", false ) == activity_action::start_fire );
    CHECK( daily_activity( "ACT_WASH", false ) == activity_action::wash );
    CHECK_FALSE( daily_activity( "ACT_VEHICLE_REPAIR", false ) );
    CHECK_FALSE( daily_activity( "ACT_VEHICLE_DECONSTRUCTION", false ) );
    CHECK_FALSE( daily_activity( "ACT_NULL", false ) );
}

TEST_CASE( "Player animation transitions connect kneeling and sleep poses", "[fp3d][vrm][daily_activity]" )
{
    using namespace fp3d_player_model;
    using action = activity_action;
    activity_playback playback;
    activity_durations duration;
    duration.fill( .25f );
    activity_input input;
    const auto step = [&]( int tick ) {
        return playback.update( tick, input, duration, false )[1].action;
    };
    input.full_body = action::kneeling_work;
    CHECK( step( 0 ) == action::kneel_down );
    CHECK( step( 100 ) == action::kneel_down );
    CHECK( step( 200 ) == action::kneel_down );
    CHECK( step( 300 ) == action::kneeling_work );
    input.full_body.reset();
    CHECK( step( 400 ) == action::stand_from_kneel );
    CHECK( step( 500 ) == action::stand_from_kneel );
    CHECK( step( 600 ) == action::stand_from_kneel );
    CHECK( step( 700 ) != action::stand_from_kneel );

    input.full_body = action::sleep;
    CHECK( step( 800 ) == action::lie_down );
    CHECK( step( 900 ) == action::lie_down );
    CHECK( step( 1000 ) == action::lie_down );
    CHECK( step( 1100 ) == action::sleep );
    input.full_body.reset();
    CHECK( step( 1200 ) == action::get_up );
    CHECK( step( 1300 ) == action::get_up );
    CHECK( step( 1400 ) == action::get_up );
    CHECK( step( 1500 ) != action::get_up );

    input.full_body = action::kneeling_work;
    CHECK( step( 1600 ) == action::kneel_down );
    input.full_body.reset();
    input.stationary = false;
    CHECK( step( 1700 ) != action::stand_from_kneel );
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
            const auto id = static_cast<activity_action>( action - 1 );
            if( id == activity_action::door_interact ) {
                CHECK( entry.mask == fp3d_player_model::activity_mask::upper_body );
                CHECK( clip.duration == Approx( 1.1f ) );
            } else if( id == activity_action::nod_yes ) {
                CHECK( entry.mask == fp3d_player_model::activity_mask::upper_body );
                CHECK( definition.file == "activity-ual2-yes.glb" );
                CHECK_FALSE( clip.loops );
                CHECK( clip.duration == Approx( 2.5f ) );
            } else if( id == activity_action::unarmed_punch ) {
                CHECK( entry.mask == fp3d_player_model::activity_mask::upper_body );
                CHECK( definition.file == "activity-unarmed.glb" );
                CHECK_FALSE( clip.loops );
                CHECK( clip.duration == Approx( .7466667f ) );
            } else if( id == activity_action::pick_up_low ) {
                CHECK( entry.mask == fp3d_player_model::activity_mask::full_body );
                CHECK( definition.file == "activity-ual1-kneeling.glb" );
                CHECK( clip.duration == Approx( 1.933333f ) );
                const auto hips = std::find_if( clip.tracks.begin(), clip.tracks.end(), []( const auto &track ) {
                    return track.kind == track_kind::translation;
                } );
                REQUIRE( hips != clip.tracks.end() );
                REQUIRE_FALSE( hips->values.empty() );
                const auto lowest = std::min_element( hips->values.begin(), hips->values.end(),
                []( const vec4 & a, const vec4 & b ) {
                    return a[2] < b[2];
                } );
                CHECK( hips->values.front()[2] - ( *lowest )[2] > .4f );
            }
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

TEST_CASE( "A nod plays exactly once per activation", "[fp3d][wheel][character_nod]" )
{
    using namespace fp3d_player_model;
    activity_playback playback;
    activity_durations durations{};
    durations[static_cast<unsigned>( activity_action::nod_yes )] = 2.5f;
    activity_input input;
    input.one_shot = activity_event{ activity_action::nod_yes, 1 };
    playback.update( 0, input, durations, false );
    for( std::uint64_t ms = 50; ms <= 2450; ms += 50 ) {
        const auto layers = playback.update( ms, input, durations, false );
        CHECK( layers[5].action == activity_action::nod_yes );
        CHECK( layers[5].time == Approx( ms * .001f ) );
    }
    for( std::uint64_t ms = 2500; ms <= 3000; ms += 50 ) {
        playback.update( ms, input, durations, false );
    }
    auto layers = playback.update( 3050, input, durations, false );
    CHECK( layers[4].weight == 0.f );
    CHECK( layers[5].weight == 0.f );
    input.one_shot->sequence = 2;
    layers = playback.update( 3100, input, durations, false );
    CHECK( layers[5].action == activity_action::nod_yes );
    CHECK( layers[5].time == 0.f );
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
        apply_player_animation( avatar, core, { player_action::crouch_idle, .23f } );
        layers[0] = { activity_action::door_interact, .45f, 1.f };
        apply_activity_pose( avatar, motions, layers );
        for( const auto *role : { "hips", "leftUpperLeg", "rightUpperLeg", "leftFoot", "rightFoot" } ) {
            const auto node = model->humanoid.at( role );
            CHECK( avatar.pose()[node] == crouch[node] );
        }
        CHECK( avatar.pose()[arm].rotation != crouch[arm].rotation );

        apply_player_animation( avatar, core, { player_action::idle, 0.f } );
        const auto upright = world_matrices( *model, &avatar.pose() )[core.hips][13];
        layers[0] = { activity_action::pick_up_low, .9f, 1.f };
        apply_activity_pose( avatar, motions, layers );
        CHECK( world_matrices( *model, &avatar.pose() )[core.hips][13] < upright - .15f );

        apply_player_animation( avatar, core, { player_action::crouch_idle, .23f } );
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

TEST_CASE( "VRM short strands do not flip on a single player step", "[fp3d][vrm_spring_motion]" )
{
    using namespace fp3d_vrm;
    auto res = std::make_shared<model>();
    res->nodes.resize( 3 );
    res->node_order = { 0, 1, 2 };
    res->nodes[1].parent = 0;
    res->nodes[2].parent = 1;
    res->nodes[1].rest_transform.translation[1] = -.03f;
    res->nodes[2].rest_transform.translation[1] = -.03f;
    const spring_joint first{ 0, .012f, .9f, .12f, { 0.f, -1.f, 0.f }, .65f };
    auto second = first;
    second.node = 1;
    auto third = first;
    third.node = 2;
    res->springs.push_back( { { first, second, third }, {}, std::nullopt, false } );
    instance avatar( res );
    secondary_motion effect;
    effect.initialize( *res );
    secondary_view view;
    view.tile = { 0, 0, 0 };
    view.physics_quality = 1;
    float max_deflection = 0.f;
    float max_frame_change = 0.f;
    auto previous = identity_rotation;
    for( unsigned i = 0; i < 80; ++i ) {
        if( i == 5 ) {
            view.tile = { 1, 0, 0 };
            view.heading = 8.f;
        }
        effect.clear_frame_pose( avatar );
        effect.apply( avatar, i * 17, view );
        const auto q = avatar.pose()[0].rotation;
        const auto degrees = []( float cosine ) {
            return 2.f * std::acos( std::clamp( std::abs( cosine ), 0.f, 1.f ) ) * 57.2957795f;
        };
        max_deflection = std::max( max_deflection, degrees( q[3] ) );
        max_frame_change = std::max( max_frame_change, degrees(
                                       std::inner_product( previous.begin(), previous.end(), q.begin(), 0.f ) ) );
        previous = q;
    }
    CAPTURE( max_deflection, max_frame_change );
    CHECK( max_deflection > 2.f );
    CHECK( max_deflection < 55.f );
    CHECK( max_frame_change < 28.f );
    CHECK( std::abs( previous[3] ) > .995f );
}

TEST_CASE( "PMX physics wind follows the rendered avatar heading", "[fp3d][mmd][mmd_wind_direction]" )
{
    using namespace fp3d_vrm;
    using fp3d_player_model::pmx_local_airflow;
    CHECK( pmx_local_airflow( { 1.f, 0.f, 0.f }, 0.f ) == vec3{ -1.f, 0.f, 0.f } );
    CHECK( pmx_local_airflow( { 0.f, 0.f, 1.f }, 0.f ) == vec3{ 0.f, 0.f, 1.f } );
    for( const float heading : { 0.f, 45.f, 90.f, 180.f, 270.f, 315.f } ) {
        CAPTURE( heading );
        const float c = std::cos( heading * .01745329252f );
        const float s = std::sin( heading * .01745329252f );
        const vec3 forward{ s, 0.f, -c };
        const vec3 relative_air{ -forward[0], 0.f, -forward[2] };
        const vec3 local = pmx_local_airflow( relative_air, heading );
        // The rendered PMX model reflects X; rotate it by the displayed heading.
        const vec3 projected{ -c * local[0] - s * local[2], local[1],
                              -s * local[0] + c * local[2] };
        CHECK( projected[0] == Approx( relative_air[0] ).margin( 1e-5f ) );
        CHECK( projected[2] == Approx( relative_air[2] ).margin( 1e-5f ) );
        CHECK( projected[0] * forward[0] + projected[2] * forward[2] < -.99f );
    }
}

TEST_CASE( "Local VRM springs remain stable while walking and turning", "[.][vrm_spring_asset]" )
{
    using namespace fp3d_vrm;
    const auto read_asset = []( const char *key ) {
        const char *path = std::getenv( key );
        REQUIRE( path );
        std::ifstream stream( std::filesystem::u8path( path ), std::ios::binary );
        REQUIRE( stream );
        return std::string( std::istreambuf_iterator<char>( stream ), {} );
    };
    const auto resource = std::make_shared<const model>( load_model( read_asset( "CDDA_VRM_TEST_MODEL" ) ) );
    const auto bank = retarget_player_animations( *resource,
                      load_player_animations( read_asset( "CDDA_VRM_TEST_ANIMATIONS" ) ) );
    std::vector<std::uint32_t> joints;
    for( const auto &chain : resource->springs ) {
        for( const auto &joint : chain.joints ) {
            joints.push_back( joint.node );
        }
    }
    REQUIRE( joints.size() > 5 );
    const auto angular_distance = []( const vec4 &a, const vec4 &b ) {
        return 114.591559f * std::acos( std::clamp( std::abs(
                    std::inner_product( a.begin(), a.end(), b.begin(), 0.f ) ), 0.f, 1.f ) );
    };
    for( const auto tick_ms : { 7u, 17u, 33u } ) {
        instance avatar( resource );
        secondary_motion effect;
        effect.initialize( *resource );
        REQUIRE( effect.spring_count() > 5 );
        secondary_view view;
        view.physics_quality = 1;
        std::vector<vec4> previous( joints.size(), identity_rotation );
        float max_effect = 0.f;
        unsigned jump_frames = 0;
        for( unsigned t = 0; t <= 1800; t += tick_ms ) {
            effect.clear_frame_pose( avatar );
            const bool walking = t >= 400 && t < 1000;
            const float walk_progress = std::clamp( ( static_cast<float>( t ) - 400.f ) / 600.f, 0.f, 1.f );
            view.tile = { 13700 + ( walk_progress >= .5f ? 1 : 0 ), -14500, 2 };
            view.planar_position = std::array<double, 2>{ 13700.0 + walk_progress, -14500.0 };
            view.heading = 12.f * walk_progress;
            view.wind = { walking ? -.13f : .025f, 0.f, .03f };
            apply_player_animation( avatar, bank, { walking ? player_action::walk : player_action::idle,
                                                 t * .001f } );
            const auto base = avatar.pose();
            effect.apply( avatar, t, view );
            float jump = 0.f;
            for( std::size_t i = 0; i < joints.size(); ++i ) {
                const auto node = joints[i];
                const auto offset = normalized_rotation( compose_rotation( inverse_rotation( base[node].rotation ),
                                    avatar.pose()[node].rotation ) );
                max_effect = std::max( max_effect, angular_distance( identity_rotation, offset ) );
                if( walking && t > 400 + 2 * tick_ms && t < 1000 - 2 * tick_ms ) {
                    jump = std::max( jump, angular_distance( previous[i], offset ) );
                }
                previous[i] = offset;
            }
            jump_frames += jump > 36.f;
        }
        CAPTURE( tick_ms, max_effect, jump_frames );
        CHECK( max_effect > 2.f );
        CHECK( max_effect < 70.f );
        CHECK( jump_frames == 0 );
    }
}

TEST_CASE( "Local VRM spring tips follow wind in rendered coordinates", "[.][vrm_spring_wind_asset]" )
{
    using namespace fp3d_vrm;
    const char *path = std::getenv( "CDDA_VRM_TEST_MODEL" );
    REQUIRE( path );
    std::ifstream stream( std::filesystem::u8path( path ), std::ios::binary );
    REQUIRE( stream.good() );
    const auto resource = std::make_shared<const model>( load_model( std::string(
                              std::istreambuf_iterator<char>( stream ), {} ) ) );
    std::vector<pose_joint> tips;
    for( const auto &chain : resource->springs ) {
        if( chain.joints.size() >= 2 ) {
            tips.push_back( { chain.joints.back().node, std::nullopt } );
        }
    }
    REQUIRE( tips.size() > 5 );
    for( const float heading : { 0.f, 90.f, 180.f, 270.f } ) {
        CAPTURE( heading );
        const float c = std::cos( heading * .01745329252f );
        const float s = std::sin( heading * .01745329252f );
        // Avatar forward in the scene is (s, 0, -c). Compare the same rig
        // under opposing winds, using actual render skin palettes for the tips.
        const auto sample = [&]( float sign ) {
            instance avatar( resource );
            secondary_motion effect;
            effect.initialize( *resource );
            secondary_view view;
            view.heading = heading;
            view.wind = { -s * sign, 0.f, c * sign };
            for( unsigned tick = 0; tick <= 400; tick += 16 ) {
                effect.clear_frame_pose( avatar );
                effect.apply( avatar, tick, view );
            }
            std::vector<skin_matrices> palette;
            skin_palette( *resource, tips, world_matrices( *resource, &avatar.pose() ), {}, palette );
            return palette;
        };
        const auto trailing = sample( 1.f );
        const auto leading = sample( -1.f );
        float sum = 0.f;
        for( std::size_t i = 0; i < tips.size(); ++i ) {
            const float dx = trailing[i].position[0][3] - leading[i].position[0][3];
            const float dz = trailing[i].position[2][3] - leading[i].position[2][3];
            const float east = c * dx - s * dz;
            const float south = s * dx + c * dz;
            sum += -s * east + c * south;
        }
        CHECK( sum / tips.size() > .001f );
    }
}

TEST_CASE( "VRM spring inertia trails world movement and recovers after reversing",
           "[fp3d][vrm_spring_direction]" )
{
    using namespace fp3d_vrm;
    auto resource = std::make_shared<model>();
    resource->nodes.resize( 2 );
    resource->node_order = { 0, 1 };
    resource->nodes[1].parent = 0;
    resource->nodes[1].rest_transform.translation = { 0.f, -.03f, 0.f };
    const spring_joint root{ 0, 0.f, .9f, 0.f, { 0.f, -1.f, 0.f }, 1.f };
    auto leaf = root;
    leaf.node = 1;
    resource->springs.push_back( { { root, leaf }, {}, std::nullopt, false } );
    const auto local_tail = [&]( const instance &avatar ) {
        return rotate_vector( avatar.pose()[0].rotation, resource->nodes[1].rest_transform.translation );
    };
    for( const float heading : { 0.f, 90.f, 180.f, 270.f } ) {
        for( const auto &direction : { std::array<double, 2>{ 1., 0. },
                                     std::array<double, 2>{ 0., -1. },
                                     std::array<double, 2>{ -1., 0. },
                                     std::array<double, 2>{ 0., 1. } } ) {
            CAPTURE( heading, direction );
            instance avatar( resource );
            secondary_motion effect;
            effect.initialize( *resource );
            secondary_view view;
            view.tile = { 0, 0, 0 };
            view.heading = heading;
            view.planar_position = std::array<double, 2>{ 0., 0. };
            effect.apply( avatar, 0, view );
            const auto tail_along_travel = [&]() {
                const auto tail = local_tail( avatar );
                const float angle = heading * .01745329252f;
                const float c = std::cos( angle );
                const float s = std::sin( angle );
                // The skin palette rotates native VRM1 +Z forward to scene -Z.
                return ( -c * tail[0] + s * tail[2] ) * direction[0] +
                       ( -s * tail[0] - c * tail[2] ) * direction[1];
            };
            const auto step = [&]( unsigned time, double travel ) {
                view.planar_position = std::array<double, 2>{ travel * direction[0], travel * direction[1] };
                effect.clear_frame_pose( avatar );
                effect.apply( avatar, time, view );
            };
            step( 17, 1. );
            CHECK( tail_along_travel() < -.001 );
            step( 34, .86 );
            step( 51, .72 );
            step( 68, .58 );
            step( 85, .44 );
            CHECK( tail_along_travel() > .001 );
        }
    }
}

TEST_CASE( "VRM springs take crosswind and turns in the rendered coordinate system",
           "[fp3d][vrm_spring_direction]" )
{
    using namespace fp3d_vrm;
    auto resource = std::make_shared<model>();
    resource->nodes.resize( 2 );
    resource->node_order = { 0, 1 };
    resource->nodes[0].rest_transform.translation[2] = .35f;
    resource->nodes[1].parent = 0;
    resource->nodes[1].rest_transform.translation[1] = -.08f;
    const spring_joint base{ 0, 0.f, .9f, 0.f, { 0.f, -1.f, 0.f }, 1.f };
    auto leaf = base;
    leaf.node = 1;
    resource->springs.push_back( { { base, leaf }, {}, std::nullopt, false } );
    const auto tail = [&]( const instance &avatar ) {
        return rotate_vector( avatar.pose()[0].rotation, resource->nodes[1].rest_transform.translation );
    };
    for( const float heading : { 0.f, 90.f, 180.f, 270.f } ) {
        instance avatar( resource );
        secondary_motion simulation;
        simulation.initialize( *resource );
        secondary_view view;
        view.heading = heading;
        view.wind = { .75f, 0.f, 0.f };
        simulation.apply( avatar, 0, view );
        simulation.clear_frame_pose( avatar );
        simulation.apply( avatar, 17, view );
        const auto t = tail( avatar );
        const float angle = heading * .01745329252f;
        CHECK( -std::cos( angle ) * t[0] + std::sin( angle ) * t[2] > .001f );
    }
    for( const float sign : { -1.f, 1.f } ) {
        instance avatar( resource );
        secondary_motion simulation;
        simulation.initialize( *resource );
        secondary_view view;
        view.tile = { 0, 0, 0 };
        simulation.apply( avatar, 0, view );
        simulation.clear_frame_pose( avatar );
        view.heading = sign * 30.f;
        simulation.apply( avatar, 17, view );
        CHECK( sign * tail( avatar )[0] > .001f );
        simulation.clear_frame_pose( avatar );
        view.heading = sign * 18.f;
        simulation.apply( avatar, 34, view );
        simulation.clear_frame_pose( avatar );
        simulation.apply( avatar, 51, view );
        CHECK( sign * tail( avatar )[0] < -.001f );
    }
}
