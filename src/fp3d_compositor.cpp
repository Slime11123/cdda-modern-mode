#include "modern_throw.h"
#include "weapon_mode.h"
#include "fp3d_fling.h"
#include "realtime_fling.h"
#include "fp3d_ui_language.h"
#include "fp3d_window_status.h"
#include "fp3d_modern_ui.h"
#include "fp3d_model_profile.h"
#include "fp3d_aiming.h"
#include "fp3d_compositor.h"
#include "fp3d_text_input.h"
#include "fp3d_walk_redraw.h"
#include "fp3d_performance.h"
#include "modern_2d_camera.h"
#include "fp3d_regression.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <vector>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <unordered_map>


#include "activity_actor_definitions.h"
#include "fp3d_daily_activity.h"
#include "avatar.h"
#include "cached_options.h"
#include "cata_tiles.h"
#include "cata_scope_helpers.h"
#include "catacharset.h"
#include "creature_tracker.h"
#include "debug.h"
#include "game.h"
#include "fp3d_attack_bar.h"
#include "realtime_creature_progress.h"
#include "fp3d_reload_ring.h"
#include "fp3d_realtime_range.h"
#include "fp3d_spell_fx.h"
#include "fp3d_spell_preview.h"
#include "realtime_sight.h"
#include "fp3d_realtime_scene_motion.h"
#include "fp3d_aim_reticle_sdl.h"
#include "fp3d_reach.h"
#include "fp3d_hit_marker.h"
#include "fp3d_monster_hit.h"
#include "fp3d_camera.h"
#include "fp3d_camera_water.h"
#include "fp3d_cell_index.h"
#include "fp3d_input.h"
#include "fp3d_interaction.h"
#include "fp3d_realtime_approach.h"
#include "fp3d_entry.h"
#include "imgui/imgui.h"
#include "fp3d_inventory.h"
#include "fp3d_materials.h"
#include "fp3d_gpu_world_qa.h"
#include "fp3d_scene.h"
#include "fp3d_vrm_placement.h"
#include "fp3d_iris_pack.h"
#include "fp3d_shaderpacks.h"
#include "fp3d_snapshot.h"
#include "fp3d_item_float.h"
#include "fp3d_peer_scene.h"
#include "fp3d_placement.h"
#if defined(_WIN32)
#include "fp3d_admission.h"
#include "fp3d_room_chat.h"
#include "fp3d_multiplayer.h"
#endif
#include "map.h"
#include "mapdata.h"
#include "mission.h"
#include "monster.h"
#include "npc.h"
#include "realtime_collision.h"
#include "npc_speech.h"
#include "sounds.h"
#include "submap.h"
#include "loading_ui.h"
#include "messages.h"
#include "sdltiles.h"
#include "ui_manager.h"
#include "input.h"
#include "output.h"
#include "options.h"
#include "vehicle.h"
#include "veh_type.h"
#include "vpart_position.h"
#include "worldfactory.h"

namespace fp3d_compositor
{
namespace
{
int texture_width = 384;
int texture_height = 288;
SDL_Renderer *renderer = nullptr;
SDL_Window *window = nullptr;
SDL_Texture_Ptr menu_background;
bool enabled = false;
bool modern_2d = false;
int parked_2d_zoom = DEFAULT_TILESET_ZOOM;
bool in_world = false;
bool peer_session = false;
std::vector<realtime::monster_tether_line> peer_monster_tethers;
std::optional<Uint64> peer_secondary_start;
bool peer_secondary_short = false;
bool peer_modal = false;
int peer_posture = 0;
int peer_scene_turn = 0;
fp3d_sprite_walk::tracker world_sprite_steps;
fp3d_creature_walk::tracker world_creature_steps;
fp3d_performance::world_redraw_request turn_redraw_request;
struct visible_projectile {
    std::vector<tripoint_abs_ms> path;
    fp3d_projectile_fx::kind type;
    std::optional<Uint64> animation_start;
    bool realtime;
    fp3d_projectile_fx::trace_offsets offsets;
};
std::vector<visible_projectile> world_projectiles;
struct activity_pose {
    fp3d_player_model::activity_action action;
    std::optional<tripoint_abs_ms> target;
};
fp3d_player_model::locomotion_input player_motion;
std::optional<activity_pose> player_panel_pose;
std::uint64_t player_activity_sequence = 0;
std::uint64_t player_activity_timestamp = 0;
std::optional<int> player_face_hp;
std::optional<Uint64> player_face_hurt_at;
std::optional<tripoint_abs_ms> player_dialogue_target;
std::optional<Uint64> player_dialogue_reply;
bool dialogue_input = false;
struct death_camera_state {
    fp3d_camera::pose source;
    fp3d_camera::view_mode mode;
    tripoint_abs_ms origin;
    Uint64 started;
    float orbit_distance;
};
std::optional<death_camera_state> death_camera;
constexpr Uint64 death_cinematic_ms = 2200;
fp3d_vrm::player_placement player_location;
fp3d_vrm::overhead_melee_facing player_melee_facing;
std::optional<std::array<double, 2>> player_air_position;
unsigned player_air_tick = 0;
fp3d_vrm::vec3 player_air_velocity{};
std::optional<fp3d_vrm::vec2> player_drag_look;
bool preloading_iris = false;
bool world_input = false;
bool construction_input = false;
bool overlay_input = false;
bool context_dropdown = false;
bool quick_wheel_input = false;
bool panel_input = false;
bool realtime_panel_input = false;
bool native_modal_hud = false;
std::string active_input_category;
Uint64 panel_pointer_at = 0;
Uint64 panel_pose_frame_at = 0;
bool vehicle_status_popup = false;
bool modern_aiming = false;
bool aiming_input = false;
bool reticle_aim_menu = false;
std::optional<float> reticle_steadiness;
std::string reticle_aim_action;
std::optional<tripoint_abs_ms> aimed_creature;
// Tile the aim cursor actually rests on (creature, item or empty tile). Only
// used to place the modern HUD markers; selection and firing still come from
// the native targeting code.
std::optional<tripoint_abs_ms> aimed_tile;
bool available = false;
// Native GPU UI bring-up has no 3D renderer yet. Keep 3D unavailable
// independently of shared 2D presentation and input.
bool gpu_2d_available = false;
bool gpu_world_qa_attempted = false;
std::optional<fp3d_gpu_world_qa::prepared_world> gpu_world_qa_pending;
std::unique_ptr<fp3d_gpu::scene_target> gpu_world_qa_preview;
bool gpu_world_qa_composited = false;
std::unique_ptr<fp3d_gpu_world_qa::live_world> gpu_live_world;

fp3d_player_model::player_display avatar_display_options()
{
    return { get_option<int>( "FP3D_PLAYER_VRM_SCALE" ) / 100.f,
             get_option<bool>( "FP3D_PLAYER_VRM_OUTLINE" ) };
}

fp3d_vrm::vec3 avatar_wind( const fp3d_weather::state &weather, unsigned now,
                           const fp3d_vrm::vec3 &velocity )
{
    const float exposure = weather.outdoors ? 1.f : .18f;
    const bool linked = get_option<bool>( "FP3D_PLAYER_WIND" );
    const float breeze = now * .001f;
    const float east = linked ? weather.wind_x * exposure - velocity[0] * .10f : 0.f;
    const float south = linked ? weather.wind_z * exposure - velocity[2] * .10f : 0.f;
    return { std::clamp( east + .045f * std::sin( breeze * 1.7f ), -2.f, 2.f ), 0.f,
             std::clamp( south + .035f * std::cos( breeze * 1.3f ), -2.f, 2.f ) };
}

class model_preview
{
    public:
        explicit model_preview( SDL_Renderer *owner ) : renderer_( owner ),
            device_( SDL_GetGPURendererDevice( owner ) ), player_( device_ ) {}

        ~model_preview() {
            SDL_FlushRenderer( renderer_ );
            if( pending_ ) {
                SDL_WaitForGPUFences( device_, true, &pending_, 1 );
                SDL_ReleaseGPUFence( device_, pending_ );
            }
        }

        player_preview_frame draw( const std::string &selection, int edge, fp3d_player_model::player_action action,
                                   float heading, float zoom, const fp3d_vrm::vec3 &wind,
                                   std::optional<fp3d_player_model::activity_action> activity ) {
            last_draw_ = SDL_GetTicks();
            // Sample the latest interaction only when a render slot is free.
            // Never give ImGui the texture that the GPU is still writing.
            if( pending_ ) {
                if( !SDL_QueryGPUFence( device_, pending_ ) ) {
                    return completed_frame( selection );
                }
                SDL_ReleaseGPUFence( device_, pending_ );
                pending_ = nullptr;
                front_ = back_;
            }
            const auto display = avatar_display_options();
            fp3d_gpu_camera_math::camera view;
            const float height = player_.rest_height();
            view.yaw_degrees = 180.f;
            view.eye_height = .50f * height * display.scale;
            view.eye_south = -1.96f * height / zoom;
            view.horizontal_fov_degrees = 46.f;
            view.near_clip = .02f;
            view.far_clip = 48.f;
            fp3d_player_model::face_view face;
            face.auto_blink = get_option<bool>( "FP3D_PLAYER_VRM_BLINK" );
            face.eye_tracking = get_option<bool>( "FP3D_PLAYER_VRM_GAZE" );
            face.target = fp3d_vrm::vec3{ 0.f, view.eye_height, view.eye_south };
            fp3d_player_model::secondary_view secondary;
            secondary.springs_enabled = get_option<bool>( "FP3D_PLAYER_VRM_SPRINGS" );
            secondary.physics_quality = get_option<int>( "FP3D_PLAYER_PHYSICS_QUALITY" );
            secondary.heading = heading;
            secondary.wind = wind;
            fp3d_player_model::placement_frame placement;
            placement.heading = heading;
            player_.update( selection, {}, face, secondary, placement, display, action, activity );
            if( !player_.selection_ready() ) {
                return { nullptr, player_.load_error() };
            }
            if( !SDL_FlushRenderer( renderer_ ) ) {
                return { nullptr, SDL_GetError() };
            }
            const auto size = static_cast<Uint32>( std::clamp( ( edge + 31 ) / 32 * 32, 96, 1024 ) );
            back_ = front_ ? 1u - *front_ : 0u;
            auto &target = targets_[back_];
            if( target.width() != size ) {
                target.reset();
                if( !target.initialize( renderer_, size, size ) ) {
                    return { nullptr, SDL_GetError() };
                }
            }
            // Refit once the selected model's measured bind-pose height is available.
            const float fitted_height = player_.rest_height();
            view.eye_height = .50f * fitted_height * display.scale;
            view.eye_south = -1.96f * fitted_height / zoom;
            const auto camera = fp3d_gpu_camera_math::clip_from_world( view );
            auto *command = SDL_AcquireGPUCommandBuffer( device_ );
            if( !camera || !command ) {
                if( command ) {
                    SDL_CancelGPUCommandBuffer( command );
                }
                return { nullptr, SDL_GetError() };
            }
            SDL_GPUColorTargetInfo color{};
            color.texture = target.native_color();
            color.clear_color = { .072f, .070f, .061f, 1.f };
            color.load_op = SDL_GPU_LOADOP_CLEAR;
            color.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPUDepthStencilTargetInfo depth{};
            depth.texture = target.depth();
            depth.clear_depth = 1.f;
            depth.load_op = SDL_GPU_LOADOP_CLEAR;
            depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
            auto *pass = SDL_BeginGPURenderPass( command, &color, 1, &depth );
            if( !pass ) {
                SDL_CancelGPUCommandBuffer( command );
                return { nullptr, SDL_GetError() };
            }
            const fp3d_gpu::directional_light light{ { -.38f, .61f, -.69f, .65f }, { .72f, 0, 0, 0 } };
            fp3d_gpu::atmosphere_uniforms atmosphere;
            atmosphere.eye_and_light_count = { view.eye_east, view.eye_height, view.eye_south, 0.f };
            const bool drawn = player_.draw( command, pass, *camera, light, atmosphere, {}, {}, false ) &&
                               player_.draw( command, pass, *camera, light, atmosphere, {}, {}, true );
            SDL_EndGPURenderPass( pass );
            if( !drawn ) {
                SDL_CancelGPUCommandBuffer( command );
                return { nullptr, SDL_GetError() };
            }
            pending_ = SDL_SubmitGPUCommandBufferAndAcquireFence( command );
            if( pending_ ) {
                selections_[back_] = selection;
                features_[back_] = player_.features();
            }
            if( pending_ && std::getenv( "CDDA_FP3D_VRM_QA_PREVIEW" ) &&
                ( reported_action_ != action || reported_activity_ != activity ||
                  reported_heading_ != heading || reported_zoom_ != zoom ) ) {
                reported_action_ = action;
                reported_activity_ = activity;
                reported_heading_ = heading;
                reported_zoom_ = zoom;
                const auto stamp = player_.frame_stamp();
                const auto *resource = player_.active_resource();
                const bool shared = resource && gpu_live_world && gpu_live_world->player_resource() == resource;
                SDL_LogInfo( SDL_LOG_CATEGORY_RENDER,
                             "fp3d: VRM preview submitted %s (instance=%llu, pose=%llu, yaw=%.1f, zoom=%.2f, shared=%d)",
                             activity ? fp3d_player_model::activity_clips[static_cast<unsigned>( *activity )].name.data() :
                             fp3d_player_model::player_action_names[static_cast<unsigned>( action )].data(),
                             static_cast<unsigned long long>( stamp.instance ),
                             static_cast<unsigned long long>( stamp.poses ), heading, zoom, shared );
            }
            return pending_ ? completed_frame( selection ) :
                   player_preview_frame{ nullptr, SDL_GetError() };
        }

        bool visible_recently( Uint64 now ) const {
            return last_draw_ && now - *last_draw_ < 100;
        }

        void reload( bool populate_disk ) {
            player_.reload_selection( populate_disk );
        }

    private:
        SDL_Renderer *renderer_;
        SDL_GPUDevice *device_;
        fp3d_player_model::player_renderer player_;
        player_preview_frame completed_frame( const std::string &selection ) {
            if( front_ && selections_[*front_] == selection ) {
                return { targets_[*front_].color(), {}, features_[*front_] };
            }
            return {};
        }

        std::array<fp3d_gpu::scene_target, 2> targets_;
        std::array<std::string, 2> selections_;
        std::array<fp3d_player_model::model_features, 2> features_;
        std::optional<unsigned> front_;
        unsigned back_ = 0;
        SDL_GPUFence *pending_ = nullptr;
        std::optional<Uint64> last_draw_;
        std::optional<fp3d_player_model::player_action> reported_action_;
        std::optional<fp3d_player_model::activity_action> reported_activity_;
        float reported_heading_ = 0.f;
        float reported_zoom_ = 1.f;
};

std::unique_ptr<model_preview> avatar_preview;
struct gpu_view_state {
    struct feature_metrics {
        unsigned light_cells = 0;
        unsigned vehicle_batches = 0;
        unsigned furniture = 0;
        unsigned wheels = 0;
        unsigned auxiliary_tiles = 0;
    };
    fp3d_camera::pose camera;
    tripoint_abs_ms origin;
    unsigned geometry_generation;
    unsigned render_generation;
    unsigned material_revision;
    bool overhead;
    float aspect;
    float pointer_reach;
    unsigned pickup_revision = 0;
    unsigned contents_generation = 0;
    std::uint64_t submission = 0;
    feature_metrics iris_feature{};
    bool camera_transition = false;
    bool placement = false;
    float structure_opacity = 1.f;
};
std::optional<fp3d_compositor::pickup_highlight> pickup_source_highlight;
unsigned pickup_revision = 0;
std::optional<gpu_view_state> pending_gpu_view;
fp3d_gpu::frame_presentation<gpu_view_state> gpu_views;
unsigned vehicle_qa_capture = 0;
Uint64 vehicle_qa_settle = 0;


const char *gpu_world_composite_path()
{
    const char *path = std::getenv( "CDDA_FP3D_GPU_WORLD_QA_COMPOSITE_PATH" );
    return path && *path ? path : nullptr;
}
bool draw_permitted = true;
bool selftest = false;
std::vector<map_overlay> native_map_overlays;
std::unordered_map<std::string, SDL_Texture_Ptr> overlay_icons;
unsigned overlay_icon_revision = 0;
bool selftest_initial_3d = false;
bool selftest_initial_modern = false;
unsigned toggles = 0;
unsigned frames = 0;
unsigned test_step = 0;
int original_width = 0;
int original_height = 0;
Uint32 next_toggle = 0;
float yaw = 0.0f;
float pitch = 0.0f;
// Overhead ("god view") camera. This is a camera type, not a rendering mode:
// 3D stays enabled and the same snapshot, materials and HUD pipeline are used.
// Its angles are kept separately from the first-person yaw/pitch so switching
// back restores the original facing and elevation exactly.
bool overhead_view = false;
bool placement_picker = false;
bool placement_view = false;
bool restore_placement_frame = false;
bool third_person_view = false;
bool third_camera_locked = true;
bool transition_overhead = false;
bool transition_third = false;
float third_distance = fp3d_camera::third_default_distance;
float third_boom_length = 0.f;
float third_aim_blend = 0.f;
unsigned third_boom_tick = 0;
fp3d_camera::orbit orbit_camera;
bool orbit_dragging = false;
right_camera_drag camera_drag;
modern_2d_camera overhead_pan;
std::optional<tripoint_abs_ms> pointer_room;
std::optional<tripoint_abs_ms> curtain_peek;
point curtain_direction;

// A right-click the overhead view consumed, waiting for the world dispatcher to
// turn it into an ordinary secondary select.
bool secondary_select_pending = false;
std::set<SDL_Keycode> highlight_keys;
std::optional<fp3d_hud::command> hud_command;
std::optional<fp3d_targeting::target> secondary_select_tile;
std::optional<fp3d_targeting::target> dispatched_secondary_tile;
point secondary_select_mouse;
// Last pointer position inside the world viewport, in normalised device
// coordinates. The overhead camera has a free cursor, so picking needs it.
struct pointer_state {
    bool inside = false;
    float ndc_x = 0;
    float ndc_y = 0;
} pointer;
std::optional<fp3d_snapshot::scene_snapshot> latest_scene;
fp3d_iris::sky_sampling_cache native_sky_sampling;
std::optional<fp3d_hud::data> latest_2d_hud;
unsigned published_generation = 0;
unsigned light_inputs_generation = 0;
std::optional<std::uint64_t> motion_tick;
double motion_fraction = 1.0;
fp3d_realtime::scene_motion local_motion;
unsigned contents_generation = 0; // Native publications only; camera masks do not change atlas contents.
fp3d_horizons::manager horizons;
bool horizons_materials_dirty = false;
double horizons_main_ms = 0;
unsigned prepared_generation = 0;
fp3d_camera::follower camera;
fp3d_camera::rider_follower boarded_camera;
fp3d_camera::swing held_swing;
fp3d_camera::view_transition camera_transition;
bool transition_redraw_pending = false;
tripoint_abs_ms transition_origin = tripoint_abs_ms::zero;

bool visual_overhead()
{
    return curtain_peek.has_value() || placement_view || overhead_view || ( transition_overhead && !third_person_view &&
                              camera_transition.active( SDL_GetTicks() ) );
}

bool swing_pending = false;
bool thrust_swing = false;
struct recent_hit_record {
    tripoint_abs_ms position;
    unsigned at = 0;
};
std::vector<recent_hit_record> recent_hits;
float crouch_eye_offset = 0.0f;
unsigned crouch_eye_tick = 0;
std::optional<tripoint_abs_ms> accepted_walk;
std::optional<tripoint_abs_ms> queued_walk_center;
struct continuous_player_position {
    double x;
    double y;
    int z;
};
std::optional<continuous_player_position> realtime_player_position;
std::optional<float> realtime_aim_steadiness;
bool realtime_weapon_raised = false;
float viewport_x = 0;
float viewport_y = 0;
float viewport_width = 0;
float viewport_height = 0;

void reset_pointer_room()
{
    pointer_room.reset();
    if( latest_scene && latest_scene->pointer_room ) {
        latest_scene->pointer_room.reset();
        latest_scene->render_generation = ++published_generation;
        light_inputs_generation = latest_scene->render_generation;
        pending_gpu_view.reset();
        gpu_world_qa_pending.reset();
    }
}

static float player_lift()
{
    if( peer_session ) {
        const float height = fp3d_fling::lift( peer_posture );
        const auto *view = fp3d_multiplayer::peer_view::presented;
        if( height && view && latest_scene ) {
            const auto &p = latest_scene->origin;
            const auto tile = view->terrain.cells.find( { p.x(), p.y() } );
            return fp3d_fling::clearance( height, tile != view->terrain.cells.end() && tile->second.covered );
        }
        return height;
    }
    if( g && realtime_player_position ) {
        const avatar &who = get_avatar();
        if( const float height = realtime::fling_queue::height( who.realtime_entity_id() ) ) {
            return fp3d_fling::clearance( height, !get_map().is_outside( who.pos_bub() ) );
        }
    }
    return 0.f;
}

// One camera pose for the world FBO, reticle ray and target details.
fp3d_camera::offset visual_camera( unsigned now )
{
    if( !latest_scene ) {
        return {};
    }
    // Native stance controls posture. Smooth only the camera's presentation
    // offset; physics, aiming and interaction share this exact eye position.
    const float desired = latest_scene->player_crouching && !latest_scene->rider ? -.43f : 0.0f;
    const float elapsed = crouch_eye_tick ? ( now - crouch_eye_tick ) * .001f : 1.f;
    crouch_eye_tick = now;
    crouch_eye_offset += ( desired - crouch_eye_offset ) * ( 1.f - std::exp( -22.f * elapsed ) );
    if( std::abs( desired - crouch_eye_offset ) < .0001f ) {
        crouch_eye_offset = desired;
    }
    fp3d_camera::offset result = latest_scene->rider && boarded_camera.active() ?
                                 boarded_camera.relative_to( latest_scene->origin, now ) :
                                 camera.relative_to( latest_scene->origin, now );
    if( realtime_player_position && !latest_scene->rider ) {
        const auto [x, y, z] = *realtime_player_position;
        if( z == latest_scene->origin.z() ) {
            result.x = static_cast<float>( x - latest_scene->origin.x() - 0.5 );
            result.y = static_cast<float>( y - latest_scene->origin.y() - 0.5 );
        }
    }
    result.height = latest_scene->submerged_eye_height.value_or( result.height + crouch_eye_offset + player_lift() );
    return result;
}

// The camera pose the frame is actually drawn with. Fullscreen post effects,
// shadow passes, local lights, the reticle/pointer ray and the HUD all read this
// one pose, so an overhead frame can never be composited with first-person
// parameters.
std::optional<fp3d_camera::pose> vehicle_qa_camera()
{
    if( !fp3d_regression::vehicle_fixture_ready() ) {
        return std::nullopt;
    }
    if( std::getenv( "CDDA_FP3D_VEHICLE_QA_INTERIOR" ) ) {
        if( std::getenv( "CDDA_FP3D_VEHICLE_QA_CABINS" ) ) {
            return fp3d_camera::pose{ 90.f, 3.f, visual_camera( SDL_GetTicks() ) };
        }
        return fp3d_camera::pose{ 90.f, 13.f, visual_camera( SDL_GetTicks() ) };
    }
    using fp3d_camera::pose;
    if( std::getenv( "CDDA_FP3D_VEHICLE_QA_CABINS" ) ) {
        const std::array<pose, 12> views{ {
                { 0.f, 58.f, { 1.f, 13.f, 28.f } },
                { -54.f, 16.f, { 5.6f, -6.1f, 3.9f } }, // box van from cab side
                { 82.f, 13.f, { -9.4f, -11.f, 3.1f } }, // closed rear shutter
                { 0.f, 18.f, { 9.8f, -5.1f, 3.9f } }, // passenger van
                { 0.f, 19.f, { -11.2f, -5.2f, 3.9f } }, // sliding-door van
                { -13.f, 13.f, { -.7f, 7.2f, 3.9f } }, // school bus
                { 4.f, 14.f, { 12.2f, 9.3f, 4.4f } }, // city bus side
                { 73.f, 11.f, { 1.5f, .15f, 3.f } }, // city bus rear
                { 0.f, 65.f, { -12.8f, 10.0f, 9.4f } }, // open RV roof
                { 0.f, 26.f, { 3.2f, 13.f, 4.9f } }, // motorhome van
                { 78.f, 14.f, { -21.2f, 17.1f, 3.3f } }, // open cargo shutter
                { 0.f, 52.f, { 9.f, 22.0f, 13.2f } } // touring and prison coaches
            } };
        return views[std::min<std::size_t>( vehicle_qa_capture, views.size() - 1 )];
    }
    if( std::getenv( "CDDA_FP3D_VEHICLE_QA_CARTS" ) ) {
        if( vehicle_qa_capture < 5 ) {
            return pose{ 0.f, 54.f, { 0.f, vehicle_qa_capture * 5.f - .5f, 12.5f } };
        }
        if( vehicle_qa_capture < 15 ) {
            const float row = ( ( vehicle_qa_capture - 5 ) / 2 ) * 5.f - 10.f;
            const float x = ( vehicle_qa_capture - 5 ) % 2 == 0 ? -7.4f : 5.1f;
            return pose{ 0.f, 43.f, { x, row + 3.2f, 3.5f } };
        }
        const std::array<pose, 7> details{ {
                { 17.f, 25.f, { -10.5f, -8.05f, 1.63f } }, // shopping cart
                { -17.f, 27.f, { -9.37f, -2.89f, 1.57f } }, // wheelchair
                { 15.f, 27.f, { -5.49f, -3.0f, 1.44f } }, // wheelbarrow
                { -21.f, 31.f, { .52f, -3.62f, 1.07f } }, // skateboard
                { -20.f, 24.f, { 6.14f, 7.8f, 2.03f } }, // two-seat golf cart
                { -13.f, 32.f, { 10.5f, 12.2f, 1.87f } }, // stripped grocery cart
                { 166.f, 27.f, { -5.53f, -12.1f, 1.69f } } // intact grocery cart
            } };
        return details[std::min<std::size_t>( vehicle_qa_capture - 15, details.size() - 1 )];
    }
    if( std::getenv( "CDDA_FP3D_VEHICLE_QA_BIKES" ) ) {
        if( vehicle_qa_capture < 5 ) {
            const float row = static_cast<float>( vehicle_qa_capture );
            return pose{ 0.f, 51.f, { 0.f, row * 5.f - 1.f, 11.5f } };
        }
        const std::array<pose, 7> details{ {
                { 13.f, 19.f, { 5.5f, -5.5f, 2.1f } }, // electric bicycle and tandem
                { 2.f, 24.f, { -6.3f, -.5f, 2.4f } }, // unicycle and tricycle
                { 8.f, 19.f, { 5.8f, .3f, 2.4f } }, // scooters
                { -22.f, 18.f, { 5.8f, 4.2f, 2.1f } }, // sidecar
                { 12.f, 17.f, { -6.6f, 10.5f, 2.3f } }, // motocross and enduro
                { 11.f, 19.f, { -6.7f, 15.7f, 2.7f } }, // reverse trikes
                { -16.f, 54.f, { 7.4f, 12.8f, 4.6f } } // quad bikes
            } };
        return details[std::min<std::size_t>( vehicle_qa_capture - 5, details.size() - 1 )];
    }
    if( std::getenv( "CDDA_FP3D_VEHICLE_QA_PICKUP" ) ) {
        if( vehicle_qa_capture == 1 ) {
            return pose{ -43.f, 10.f, { 8.7f, 4.2f, 2.55f } };
        }
        if( vehicle_qa_capture == 2 ) {
            return pose{ -135.f, 11.f, { 7.0f, -7.5f, 2.7f } };
        }
        if( vehicle_qa_capture == 3 ) {
            return pose{ 62.f, 10.f, { -4.f, 2.f, 2.8f } };
        }
    }
    const std::array<pose, 5> cameras{ {
        { 20.f, 53.f, { -3.f, 10.f, 18.f } },
        { -90.f, 9.f, { 11.f, -2.f, 2.3f } },
        { 90.f, 9.f, { -6.f, -2.f, 2.3f } },
        { 0.f, 12.f, { 3.f, 6.f, 2.7f } },
        { 135.f, 31.f, { -10.f, -1.f, 5.9f } }
    } };
    return cameras[std::min<size_t>( vehicle_qa_capture, cameras.size() - 1 )];
}

// The native outside cache also marks enclosed vehicle cabins as indoors.
// Recover the building-only test for vehicle tiles (same 3x3 INDOORS rule).
static bool third_camera_building_inside( const map &here, const tripoint_bub_ms &p )
{
    if( here.is_outside( p ) ) { return false; }
    if( p.z() < 0 || !here.veh_at( p ) ) { return true; }
    for( int dx = -1; dx <= 1; ++dx ) {
        for( int dy = -1; dy <= 1; ++dy ) {
            const auto nearby = p + tripoint_rel_ms( dx, dy, 0 );
            if( here.inbounds( nearby ) &&
                here.has_flag( ter_furn_flag::TFLAG_INDOORS, nearby ) ) {
                return true;
            }
        }
    }
    return false;
}

static fp3d_camera::water_cell third_camera_water_cell( const map &here, const tripoint_bub_ms &tile )
{
    using fp3d_camera::water_cell;
    if( !here.inbounds( tile ) || here.furn( tile ).obj().movecost < 0 ||
        here.has_flag_furn( "BRIDGE", tile ) ) {
        return water_cell::dry;
    }
    const auto &terrain = here.ter( tile ).obj();
    const auto water = terrain.has_flag( ter_furn_flag::TFLAG_SWIMMABLE ) ?
                       fp3d_snapshot::terrain_water( terrain ) : std::nullopt;
    if( !water ) {
        return water_cell::dry;
    }
    if( water->submerged ) {
        return water_cell::volume;
    }
    return water->depth == fp3d_snapshot::water_depth::deep ? water_cell::deep : water_cell::shallow;
}

static fp3d_camera::water_sample third_camera_water_at( const map &here, const tripoint_bub_ms &player,
        int x, int y, float height )
{
    return fp3d_camera::sample_water_column( height, fp3d_scene::water_surface_height,
            fp3d_gpu_world_qa::shallow_water_depth, fp3d_gpu_world_qa::deep_water_depth, [&]( int z ) {
        return third_camera_water_cell( here, player + tripoint_rel_ms( x, y, z ) );
    } );
}

// Presentation-only collision against building geometry; vehicles do not retract the boom.
static bool third_camera_blocked_impl( const fp3d_camera::offset &eye, bool allow_liquid )
{
    if( peer_session || !g || !latest_scene || latest_scene->origin != get_avatar().pos_abs() ) { return false; }
    const map &here = get_map();
    const auto player = here.get_bub( latest_scene->origin );
    if( !here.inbounds( player ) ) { return true; }
    const bool inside = third_camera_building_inside( here, player ) &&
                        !( allow_liquid && third_camera_water_cell( here, player ) != fp3d_camera::water_cell::dry );
    constexpr float radius = .32f;
    constexpr float vertical = .20f;
    if( eye.height < vertical && !allow_liquid ) { return true; }
    // Follow the avatar through the doorway instead of leaving the eye outside.
    if( inside && eye.height + vertical >= fp3d_camera::floor_height ) { return true; }
    for( const float dx : { -radius, radius } ) {
        for( const float dy : { -radius, radius } ) {
            const int x = static_cast<int>( std::floor( eye.x + dx + .5f ) );
            const int y = static_cast<int>( std::floor( eye.y + dy + .5f ) );
            for( const float dh : { -vertical, vertical } ) {
                const float height = eye.height + dh;
                const int dz = static_cast<int>( std::floor( height / fp3d_camera::floor_height ) );
                const auto tile = player + tripoint_rel_ms( x, y, dz );
                const bool water_recess = allow_liquid && dz < 0 && here.inbounds( tile ) &&
                                          here.furn( tile ).obj().movecost >= 0 &&
                                          !here.has_flag_furn( "BRIDGE", tile ) &&
                                          third_camera_water_at( here, player, x, y, height ).clear_recess;
                if( !here.inbounds( tile ) || ( dz < 0 && !water_recess ) ||
                    ( !water_recess && !here.passable_ter_furn( tile ) &&
                      !( allow_liquid && third_camera_water_cell( here, tile ) != fp3d_camera::water_cell::dry ) ) ||
                    ( inside && ( dz != 0 || !third_camera_building_inside( here, tile ) ) ) ) {
                    return true;
                }
                for( int z = 1; z <= dz; ++z ) {
                    const auto floor = player + tripoint_rel_ms( x, y, z );
                    const auto below = floor + tripoint_rel_ms( 0, 0, -1 );
                    if( allow_liquid && third_camera_water_cell( here, floor ) != fp3d_camera::water_cell::dry ) {
                        continue;
                    }
                    if( !here.veh_at( floor ) && !here.veh_at( below ) ) {
                        if( here.has_floor_or_support( floor ) ) { return true; }
                    } else if( here.has_floor( floor ) || here.impassable_ter_furn( below ) ) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

static bool third_camera_blocked( const fp3d_camera::offset &eye )
{
    return third_camera_blocked_impl( eye, false );
}

static bool third_camera_solid( const fp3d_camera::offset &eye )
{
    return third_camera_blocked_impl( eye, true );
}

static std::optional<bool> third_camera_eye_underwater( const fp3d_camera::offset &eye )
{
    if( peer_session || !g || !latest_scene || latest_scene->origin != get_avatar().pos_abs() ) {
        return std::nullopt;
    }
    const map &here = get_map();
    const auto player = here.get_bub( latest_scene->origin );
    // Use the optical center for fog/refraction, not the collision footprint:
    // the edge of the boom can touch seawater while the lens is still dry.
    return third_camera_water_at( here, player, static_cast<int>( std::floor( eye.x + .5f ) ),
                                 static_cast<int>( std::floor( eye.y + .5f ) ), eye.height ).submerged;
}

static fp3d_camera::offset third_camera_anchor( const fp3d_camera::offset &visual,
        bool allow_liquid = false )
{
    const auto blocked = allow_liquid ? third_camera_solid : third_camera_blocked;
    if( !blocked( visual ) ) { return visual; }
    // An interpolated avatar can briefly overlap the doorway collision margin.
    // Retain as much of the continuous trajectory as the current room permits,
    // rather than snapping the whole camera anchor to the centre of the tile.
    return fp3d_camera::clip_camera_eye( { 0.f, 0.f, visual.height }, visual, blocked );
}

static fp3d_camera::pose third_camera_pose( unsigned now )
{
    const auto visual = visual_camera( now );
    const auto anchor = third_camera_anchor( visual, true );
    const float dt = third_boom_tick ? std::min( .1f, ( now - third_boom_tick ) / 1000.f ) : 1.f;
    third_boom_tick = now;
    const float aim_target = ( aiming_input || realtime_weapon_raised ) ? 1.f : 0.f;
    third_aim_blend += ( aim_target - third_aim_blend ) * ( 1.f - std::exp( -22.f * dt ) );
    if( std::abs( aim_target - third_aim_blend ) < .005f ) {
        third_aim_blend = aim_target;
    }
    auto view = fp3d_camera::third_person_shoulder_pose( anchor, yaw, pitch, third_distance,
                third_aim_blend );
    const auto safe = fp3d_camera::clip_camera_eye( anchor, view.eye, third_camera_solid );
    const float dx = safe.x - anchor.x;
    const float dy = safe.y - anchor.y;
    const float dz = safe.height - anchor.height;
    const float length = std::sqrt( dx * dx + dy * dy + dz * dz );
    // Retract immediately for collisions; recover and zoom out smoothly.
    third_boom_length = length < third_boom_length ? length :
                        third_boom_length + ( length - third_boom_length ) * ( 1.f - std::exp( -12.f * dt ) );
    const float factor = length > .0001f ? third_boom_length / length : 0.f;
    view.eye = { anchor.x + dx * factor, anchor.y + dy * factor, anchor.height + dz * factor };
    return view;
}

static fp3d_camera::offset first_person_wall_eye( const fp3d_camera::offset &desired )
{
    if( peer_session || !g || !latest_scene || latest_scene->rider ) {
        return desired;
    }
    const auto &you = get_avatar();
    const auto relative = you.pos_abs() - latest_scene->origin;
    if( relative.z() != 0 ) {
        return desired;
    }
    const map &here = get_map();
    const auto origin = here.get_bub( latest_scene->origin );
    const fp3d_camera::offset anchor{ static_cast<float>( relative.x() ),
                                    static_cast<float>( relative.y() ), desired.height };
    return fp3d_camera::keep_first_person_wall_clearance( anchor, desired, [&]( int x, int y ) {
        const auto p = origin + tripoint_rel_ms( x, y, 0 );
        return here.inbounds( p ) && here.ter( p ).obj().has_flag( ter_furn_flag::TFLAG_WALL ) &&
               here.impassable_ter_furn( p ) && third_camera_water_cell( here, p ) == fp3d_camera::water_cell::dry;
    } );
}

fp3d_camera::pose target_camera_pose( unsigned now )
{
    if( placement_view && !overhead_view && latest_scene ) {
        // Look down the current heading without disturbing the saved orbit or mouse look.
        const auto follow = visual_camera( now );
        const float aspect = texture_width / static_cast<float>( std::max( 1, texture_height ) );
        return fp3d_camera::orbit_pose( { yaw, 84.f, std::max( 4.5f, aspect * 2.8f ) },
                                        follow.x, follow.y,
                                        latest_scene->rider ? latest_scene->rider->deck_elevation : player_lift() * .35f );
    }
    if( const auto qa = vehicle_qa_camera() ) {
        return *qa;
    }
    if( third_person_view && latest_scene && std::getenv( "CDDA_FP3D_VRM_QA_WATER_EDGE" ) ) {
        // The isolated shoreline scene needs an observation point above the water.
        return fp3d_camera::third_person_pose( visual_camera( now ), 0.f, 24.f, 3.4f );
    }
    static const bool dynamic_player_camera_qa = std::getenv( "CDDA_FP3D_PLAYER_QA_FRAME_MOTION" ) ||
                                                 std::getenv( "CDDA_FP3D_PLAYER_QA_POSE_DETAIL" );
    if( overhead_view && latest_scene && !dynamic_player_camera_qa ) {
        if( const char *flag = std::getenv( "CDDA_FP3D_VRM_QA_DEPTH" ); flag && *flag ) {
            const std::string_view fixture( flag );
            if( fixture == "floor" || fixture == "vehicle" ) {
                return { 180.f, 75.f, { 0.f, -1.2f, 5.1f } };
            }
            if( std::getenv( "CDDA_FP3D_PLAYER_FRUSTUM_QA" ) ) {
                return { 180.f, 12.f, { 0.f, -12.f, 3.2f } };
            }
            return { 180.f, 12.f, { 0.f, -4.f, 1.65f } };
        }
    }
    if( curtain_peek && latest_scene ) {
        const auto rel = *curtain_peek - latest_scene->origin;
        auto peek = orbit_camera;
        const float length = std::hypot( curtain_direction.x, curtain_direction.y );
        if( length > 0 ) {
            peek.azimuth = std::atan2( curtain_direction.x, -curtain_direction.y ) *
                           ( 180.f / 3.14159265f );
            return fp3d_camera::orbit_pose( peek, rel.x() + 1.5f * curtain_direction.x / length,
                                            rel.y() + 1.5f * curtain_direction.y / length );
        }
        return fp3d_camera::orbit_pose( peek, rel.x(), rel.y() );
    }
    if( !placement_view && latest_scene && panel_input && pickup_source_highlight ) {
        const auto rel = pickup_source_highlight->tile - latest_scene->origin;
        if( overhead_view ) {
            auto preview = orbit_camera;
            preview.distance = pickup_source_highlight->type == pickup_highlight::kind::vehicle ? 12.f : 8.f;
            return fp3d_camera::orbit_pose( preview, rel.x(), rel.y() );
        }
        const auto eye = visual_camera( now );
        const float x = rel.x() - eye.x;
        const float y = rel.y() - eye.y;
        const float distance = std::hypot( x, y );
        if( distance > .1f ) {
            constexpr float degrees = 180.f / 3.14159265f;
            return { std::atan2( x, -y ) * degrees,
                     std::atan2( eye.height - .75f, distance ) * degrees, eye };
        }
    }
    if( third_person_view && latest_scene ) {
        return third_camera_pose( now );
    }
    if( !overhead_view || !latest_scene ) {
        return { yaw, pitch, first_person_wall_eye( visual_camera( now ) ) };
    }
    // Orbit only around already-confirmed avatar positions: the same smoothing
    // the first-person follower uses. Input intent never moves the pivot.
    const fp3d_camera::offset follow = realtime_player_position ? visual_camera( now ) :
                                       latest_scene->rider && boarded_camera.active() ?
                                       boarded_camera.relative_to( latest_scene->origin, now ) :
                                       camera.relative_to( latest_scene->origin, now );
    const auto [pan_x, pan_y] = overhead_pan.offset();
    const float angle = orbit_camera.azimuth * 3.14159265f / 180.f;
    const float scale = orbit_camera.distance / 850.f;
    return fp3d_camera::orbit_pose( orbit_camera,
                                  follow.x + ( pan_x * std::cos( angle ) - pan_y * std::sin( angle ) ) * scale,
                                  follow.y + ( pan_x * std::sin( angle ) + pan_y * std::cos( angle ) ) * scale,
                                  latest_scene->rider ? latest_scene->rider->deck_elevation : player_lift() * .35f );
}

static float death_ease( float v )
{
    v = std::clamp( v, 0.f, 1.f );
    return v * v * ( 3.f - 2.f * v );
}

static fp3d_camera::pose death_camera_pose( const death_camera_state &death, Uint64 now )
{
    using namespace fp3d_camera;
    const float t = std::clamp( static_cast<float>( now - death.started ) /
                               death_cinematic_ms, 0.f, 1.f );
    pose source = death.source;
    if( latest_scene ) {
        const auto delta = death.origin - latest_scene->origin;
        source.eye.x += delta.x();
        source.eye.y += delta.y();
        source.eye.height += delta.z() * floor_height;
    }
    const auto mix = []( const pose &a, const pose &b, float f ) {
        return pose{ a.yaw + std::remainder( b.yaw - a.yaw, 360.f ) * f,
                     a.pitch + ( b.pitch - a.pitch ) * f,
                     { a.eye.x + ( b.eye.x - a.eye.x ) * f,
                       a.eye.y + ( b.eye.y - a.eye.y ) * f,
                       a.eye.height + ( b.eye.height - a.eye.height ) * f } };
    };
    if( death.mode == view_mode::overhead ) {
        orbit close;
        close.azimuth = source.yaw;
        close.elevation = 65.f;
        close.distance = std::min( death.orbit_distance, std::clamp( death.orbit_distance * .55f, 3.f, 12.f ) );
        return mix( source, orbit_pose( close, 0.f, 0.f ), death_ease( t ) );
    }
    // Lower the eye without crossing the floor; then move behind the body.
    // Use the same map collision sweep as ordinary third-person gameplay.
    const offset low{ 0.f, 0.f, .44f };
    pose fallen{ source.yaw, 24.f, low };
    const offset anchor{ 0.f, 0.f, .65f };
    pose external = third_person_pose( anchor, source.yaw + 18.f, 25.f, 2.7f );
    external.eye = clip_camera_eye( anchor, external.eye, third_camera_blocked );
    if( death.mode == view_mode::first_person ) {
        if( t < .44f ) {
            return mix( source, fallen, death_ease( t / .44f ) );
        }
        pose view = mix( fallen, external, death_ease( ( t - .44f ) / .56f ) );
        view.eye = clip_camera_eye( anchor, view.eye, third_camera_blocked );
        return view;
    }
    pose view = mix( source, external, death_ease( t ) );
    view.eye = clip_camera_eye( anchor, view.eye, third_camera_blocked );
    return view;
}

fp3d_camera::pose camera_pose( unsigned now )
{
    if( death_camera ) {
        return death_camera_pose( *death_camera, SDL_GetTicks() );
    }
    const auto delta = latest_scene ? transition_origin - latest_scene->origin : tripoint_rel_ms::zero;
    auto view = camera_transition.sample( target_camera_pose( now ), now, delta.x(), delta.y() );
    if( !placement_view && latest_scene && !overhead_view && transition_third && camera_transition.active( now ) ) {
        const auto anchor = third_camera_anchor( visual_camera( now ), true );
        view.eye = fp3d_camera::clip_camera_eye( anchor, view.eye, third_camera_solid );
    }
    return view;
}

float overhead_pointer_reach()
{
    return std::clamp( orbit_camera.distance * 3.0f + 12.0f, 12.0f, 150.0f );
}

std::optional<gpu_view_state> targeting_view()
{
    if( !latest_scene || ( transition_third && camera_transition.active( SDL_GetTicks() ) ) ) {
        return std::nullopt;
    }
    if( !gpu_live_world ) {
        const float aspect = texture_height > 0 ? static_cast<float>( texture_width ) / texture_height : 1.f;
        gpu_view_state frame{ camera_pose( SDL_GetTicks() ), latest_scene->origin,
                               latest_scene->geometry_generation, latest_scene->render_generation,
                               fp3d_materials::revision(), visual_overhead(), aspect, overhead_pointer_reach(),
                               0, contents_generation };
        frame.structure_opacity = frame.overhead ?
                                  fp3d_camera::open_structure_opacity( orbit_camera.distance ) : 1.f;
        return frame;
    }
    const auto &view = gpu_views.target_view();
    if( !view || view->origin != latest_scene->origin || view->overhead != visual_overhead() ||
        view->geometry_generation != latest_scene->geometry_generation ) {
        return std::nullopt;
    }
    return view;
}

// Map a window position onto the world viewport in normalised device coordinates.
void update_pointer( float x, float y )
{
    pointer.inside = false;
    if( !renderer ) {
        return;
    }
    int logical_width = 0;
    int logical_height = 0;
    int output_width = 0;
    int output_height = 0;
    GetLogicalRenderSize( renderer, &logical_width, &logical_height );
    SDL_GetCurrentRenderOutputSize( renderer, &output_width, &output_height );
    if( logical_width <= 0 || logical_height <= 0 ) {
        logical_width = output_width;
        logical_height = output_height;
    }
    if( logical_width <= 0 || logical_height <= 0 ) {
        return;
    }
    const float left = viewport_x * logical_width;
    const float top = viewport_y * logical_height;
    const float width = viewport_width * logical_width;
    const float height = viewport_height * logical_height;
    if( width <= 0 || height <= 0 ) {
        return;
    }
    if( overhead() && ( peer_session || realtime_player_position ) ) {
        SDL_RenderCoordinatesFromWindow( renderer, x, y, &x, &y );
    }
    // Captured drags can leave the viewport. Keep their direction at the
    // boundary without allowing out-of-map clicks to select a world tile.
    pointer.inside = x >= left && y >= top && x < left + width && y < top + height;
    pointer.ndc_x = std::clamp( 2.0f * ( x - left ) / width - 1.0f, -1.f, 1.f );
    pointer.ndc_y = std::clamp( 1.0f - 2.0f * ( y - top ) / height, -1.f, 1.f );
}

// Snapshot-only pointer query for the overhead camera: one ray through the
// mouse position, using the exact pose the frame is drawn with. Cached because
// the HUD, the prompt and the outline all ask for it every frame.
std::optional<fp3d_targeting::target> pointing_target( const fp3d_camera::pose &pose, float aspect,
        float reach, float structure_opacity, bool fresh = false )
{
    if( !latest_scene || !pointer.inside || right_camera_dragging() ) {
        return std::nullopt;
    }
    static unsigned generation = 0;
    static fp3d_camera::pose previous_pose;
    static float previous_x = 0;
    static float previous_y = 0;
    static float previous_aspect = 0;
    static float previous_reach = 0;
    static float previous_opacity = 1.f;
    static std::optional<fp3d_targeting::target> cached;
    // Pixel-exact sprite alpha picking must not reuse a neighbour's hit after a
    // small mouse movement. HUD text has its own presentation hysteresis.
    const bool pointer_moved = pointer.ndc_x != previous_x || pointer.ndc_y != previous_y;
    if( fresh || generation != latest_scene->render_generation ||
        previous_pose.yaw != pose.yaw || previous_pose.pitch != pose.pitch ||
        previous_pose.eye.x != pose.eye.x || previous_pose.eye.y != pose.eye.y ||
        previous_pose.eye.height != pose.eye.height ||
        pointer_moved || previous_aspect != aspect || previous_reach != reach ||
        previous_opacity != structure_opacity ) {
        // Select along the on-screen ray, limited to the avatar's storey.
        // Roofs and contents on other storeys cannot occlude this pick.
        cached = fp3d_targeting::ray( *latest_scene, pose.yaw, pose.pitch, pose.eye, reach,
                                      pointer.ndc_x, pointer.ndc_y, aspect, true, true, structure_opacity, true );
        // Use the displayed frame's cutaway state, not native part_displayed().
        // A ray miss over a faded roof still has a current-floor target.
        if( !cached && structure_opacity < 1.f ) {
            const auto floor = fp3d_camera::pointer_floor( pose, aspect, pointer.ndc_x, pointer.ndc_y );
            if( floor ) {
                const auto position = latest_scene->origin + tripoint_rel_ms(
                                          static_cast<int>( std::floor( ( *floor )[0] + .5f ) ),
                                          static_cast<int>( std::floor( ( *floor )[1] + .5f ) ), 0 );
                cached = fp3d_targeting::cutaway_tile_target( *latest_scene, position );
            }
        }
        generation = latest_scene->render_generation;
        previous_pose = pose;
        previous_x = pointer.ndc_x;
        previous_y = pointer.ndc_y;
        previous_aspect = aspect;
        previous_reach = reach;
        previous_opacity = structure_opacity;
    }
    return cached;
}

void sync_mouse()
{
    // The overhead camera needs a free, visible cursor; only the first-person
    // camera owns relative mouse capture.
    const bool chat_open = fp3d_multiplayer::chat::typing();
    const bool work_pointer = fp3d_hud::displayed_work_offer != 0;
    const bool capture = !work_pointer && !chat_open && !weapon_mode::wheel_open && !realtime_panel_input && !preloading_iris && !curtain_peek &&
                         available && enabled && draw_permitted &&
                         latest_scene && window && !overhead_view && !reticle_aim_menu &&
                         SDL_GetKeyboardFocus() == window;
    const bool keyboard_world = overhead_view && enabled && draw_permitted && !aiming_input && window &&
                                SDL_GetKeyboardFocus() == window;
    if( !capture && !keyboard_world && !modern_2d_input() ) {
        fp3d_input::world_gestures().cancel();
    }
    if( capture != ( SDL_GetWindowRelativeMouseMode( window ) == true ) &&
        !SDL_SetWindowRelativeMouseMode( window, capture ) ) {
        enabled = false;
        SDL_SetWindowRelativeMouseMode( window, false );
        DebugLog( D_WARNING, D_MAIN ) << "fp3d: mouse capture failed; keeping original 2D";
    }
    if( ( work_pointer || chat_open || visual_overhead() || reticle_aim_menu || weapon_mode::wheel_open ) && enabled && !SDL_CursorVisible() ) {
        SDL_ShowCursor();
    }
}


bool env_enabled( const char *name )
{
    const char *value = std::getenv( name );
    return value && std::strcmp( value, "1" ) == 0;
}

// These caches borrow or describe a single world. They can survive a camera
// switch but must not keep an old scene or its terrain worker alive in the menu.
struct world_light_cache {
    std::optional<unsigned> light_generation;
    fp3d_iris::scene_light_cache lighting_cache;
    unsigned peer_geometry = 0;
    std::vector<fp3d_iris::block_light_source> peer_exposure;
    std::optional<fp3d_iris::light_volume_snapshot> gpu_volume;
    std::optional<tripoint_abs_ms> volume_origin;
    unsigned surface_geometry = 0;
    std::optional<tripoint_abs_ms> surface_viewer;
    fp3d_iris::shutter_light_cache surface_cache;
};
std::optional<world_light_cache> world_lights;
std::unique_ptr<fp3d_gpu_world_qa::terrain_index> world_terrain;

fp3d_gpu_world_qa::terrain_index &live_terrain_index()
{
    if( !world_terrain ) {
        world_terrain = std::make_unique<fp3d_gpu_world_qa::terrain_index>( true, true,
                        env_enabled( "CDDA_FP3D_GPU_TERRAIN_PAGES" ),
                        env_enabled( "CDDA_FP3D_IRIS_COARSE_TERRAIN_PAGES" ),
                        env_enabled( "CDDA_FP3D_IRIS_STABLE_BATCH_RANGES" ) );
    }
    return *world_terrain;
}

void release_world_caches()
{
    fp3d_monster_hit::active.clear();
    pending_gpu_view.reset();
    gpu_world_qa_pending.reset();
    gpu_views.clear();
    world_terrain.reset();
    world_lights.reset();
    native_sky_sampling.reset();
    clear_realtime_player_position();
    native_map_overlays.clear();
    overlay_icons.clear();
    overlay_icon_revision = 0;
}

void disable( const char *reason )
{
    enabled = false;
    available = false;
    selftest = false;
    sync_mouse();
    DebugLog( D_WARNING, D_MAIN ) << "fp3d: disabled: " << reason << "; keeping original 2D";
}

} // namespace

void clear_map_overlays()
{
    native_map_overlays.clear();
}

void add_map_overlay( map_overlay overlay )
{
    // The modern aiming HUD draws its own thin line of fire and target marker,
    // so the native cursor/line tiles stay out of the way. Targeting, occlusion
    // and hit resolution are untouched: only the sprite is skipped.
    if( aiming_input && ( overlay.id == "cursor" || overlay.id == "line_target" ) ) {
        return;
    }
    native_map_overlays.push_back( std::move( overlay ) );
}

const std::vector<map_overlay> &map_overlays()
{
    return native_map_overlays;
}

bool requested()
{
    // In the Windows Modern Mode build, start the real game executable directly.
    // An explicit CDDA_FP3D=0 remains a developer opt-out; other platforms keep
    // the original opt-in behavior.
    static const bool value = []() {
        const char *setting = std::getenv( "CDDA_FP3D" );
#if defined(_WIN32)
        return setting == nullptr || std::strcmp( setting, "1" ) == 0;
#else
        return setting && std::strcmp( setting, "1" ) == 0;
#endif
    }();
    return value;
}

void attach( SDL_Renderer *new_renderer, SDL_Window *new_window )
{
    if( !requested() ) {
        return;
    }
    renderer = new_renderer;
    window = new_window;
    const char *renderer_name = SDL_GetRendererName( renderer );
    const int version = SDL_GetVersion();
    SDL_GPUDevice *device = SDL_GetGPURendererDevice( renderer );
    if( !device ) {
        disable( "GPU 2D probe requires SDL GPU device" );
        return;
    }
    gpu_2d_available = true;
    const char *gpu_driver = SDL_GetGPUDeviceDriver( device );
    if( gpu_driver &&
        std::strcmp( gpu_driver, "direct3d12" ) == 0 &&
        ( SDL_GetGPUShaderFormats( device ) & SDL_GPU_SHADERFORMAT_DXBC ) ) {
        gpu_live_world = std::make_unique<fp3d_gpu_world_qa::live_world>( renderer,
                         env_enabled( "CDDA_FP3D_GPU_TERRAIN_COMPUTE" ),
                         env_enabled( "CDDA_FP3D_GPU_OCCLUSION" ) );
    }
    fp3d_shaderpacks::set_iris_gpu_device( gpu_live_world ? device : nullptr );
    const auto view = get_option<std::string>( "FP3D_VIEW" );
    const auto keys = get_option<std::string>( "FP3D_CONTROLS" );
    available = gpu_live_world != nullptr;
    enabled = available && ( view == "3d" || ( view == "auto" && default_view_3d() ) );
    if( enabled ) {
        gpu_live_world->preload_player_model( get_option<std::string>( "FP3D_PLAYER_VRM" ) );
    }
    modern_2d = keys == "modern" || ( keys == "auto" && default_modern_controls( enabled ) );
    selftest = env_enabled( "CDDA_FP3D_SELFTEST" );
    selftest_initial_3d = enabled;
    selftest_initial_modern = modern_2d;
    toggles = frames = test_step = 0;
    next_toggle = SDL_GetTicks() + 100;
    if( env_enabled( "CDDA_FP3D_CAPTURE_FRAME" ) && env_enabled( "CDDA_FP3D_QA_OVERHEAD" ) ) {
        overhead_view = true;
        if( const char *azimuth = std::getenv( "CDDA_FP3D_QA_OVERHEAD_AZIMUTH" ) ) {
            orbit_camera.azimuth = static_cast<float>( std::atof( azimuth ) );
        }
        if( const char *distance = std::getenv( "CDDA_FP3D_QA_OVERHEAD_DISTANCE" ) ) {
            orbit_camera.distance = std::clamp( static_cast<float>( std::atof( distance ) ),
                                                fp3d_camera::orbit_min_distance,
                                                fp3d_camera::orbit_max_distance );
        }
    }
    DebugLog( D_INFO, D_MAIN ) << "fp3d: attached SDL "
                              << SDL_VERSIONNUM_MAJOR( version ) << "."
                              << SDL_VERSIONNUM_MINOR( version ) << "."
                              << SDL_VERSIONNUM_MICRO( version ) << ", renderer=" << renderer_name
                              << ", driver=" << SDL_GetGPUDeviceDriver( device )
                              << "; SDL GPU 3D available=" << available;
}

static bool process_overhead_camera_event( const SDL_Event &event )
{
    if( !overhead_view || !enabled || !draw_permitted || !window ) {
        return false;
    }
    const SDL_WindowID id = SDL_GetWindowID( window );
    const bool aim_panel = aiming_input && ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureMouse;
    if( event.type == SDL_EVENT_MOUSE_MOTION && event.motion.windowID == id ) {
        update_pointer( event.motion.x, event.motion.y );
        if( orbit_dragging ) {
            if( event.motion.state & SDL_BUTTON_MMASK ) {
                orbit_camera.azimuth = std::remainder(
                                           orbit_camera.azimuth - event.motion.xrel * .35f, 360.f );
            } else {
                orbit_dragging = false;
            }
            return true;
        }
    } else if( event.type == SDL_EVENT_MOUSE_WHEEL && event.wheel.windowID == id ) {
        update_pointer( event.wheel.mouse_x, event.wheel.mouse_y );
        if( pointer.inside && !aim_panel ) {
            orbit_camera.distance = fp3d_camera::zoom_orbit_distance( orbit_camera.distance,
                                    event.wheel.y );
            return true;
        }
    } else if( ( event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP ) &&
               event.button.windowID == id && event.button.button == SDL_BUTTON_MIDDLE ) {
        update_pointer( event.button.x, event.button.y );
        if( event.type == SDL_EVENT_MOUSE_BUTTON_UP ) {
            const bool was_dragging = orbit_dragging;
            orbit_dragging = false;
            return was_dragging;
        }
        if( pointer.inside && !aim_panel ) {
            orbit_dragging = true;
            return true;
        }
    }
    return false;
}

bool process_event( const SDL_Event &event )
{
    if( !requested() ) {
        return false;
    }
    // Realtime panels keep the world visible. Pass wheel events through to
    // ImGui before the overhead or third-person camera can consume them.
    if( event.type == SDL_EVENT_MOUSE_WHEEL && ( panel_input || peer_modal ) ) {
        return false;
    }
    if( event.type == SDL_EVENT_WINDOW_FOCUS_LOST ) {
        fp3d_input::world_gestures().cancel();
        peer_secondary_start.reset();
        peer_secondary_short = false;
        highlight_keys.clear();
        reset_pointer_room();
        camera_drag.cancel();
        held_swing.reset();
        swing_pending = false;
        orbit_dragging = false;
        secondary_select_pending = false;
        secondary_select_tile.reset();
        dispatched_secondary_tile.reset();
    }
    if( peer_session && !enabled && !peer_modal && window && SDL_GetKeyboardFocus() == window &&
        ( event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP ) &&
        event.key.windowID == SDL_GetWindowID( window ) && event.key.key == SDLK_F7 &&
        !( event.key.mod & ( SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT ) ) ) {
        if( event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat ) {
            toggle_render_mode();
        }
        return true;
    }
    if( !draw_permitted || curtain_peek ) {
        return false;
    }
    if( menu_text_input() && ( event.type == SDL_EVENT_TEXT_INPUT ||
                               event.type == SDL_EVENT_TEXT_EDITING || event.type == SDL_EVENT_KEY_DOWN ||
                               event.type == SDL_EVENT_KEY_UP ) ) {
        return false;
    }
    // The peer dashboard dispatches its own seat-bound actions. Pass both
    // key edges to ImGui before the local interact gesture can swallow E.
    if( peer_session && !peer_modal &&
        ( event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP ) &&
        ( event.key.key == SDLK_E || event.key.key == SDLK_Q || event.key.key == SDLK_R ) ) {
        return false;
    }
    // The overhead drag handler consumes the button before ImGui sees it.
    if( peer_session && enabled && !peer_modal && window &&
        ( event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP ) &&
        event.button.windowID == SDL_GetWindowID( window ) ) {
        if( event.button.button == SDL_BUTTON_RIGHT ) {
            if( event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ) {
                peer_secondary_start = event.button.timestamp;
                peer_secondary_short = false;
            } else {
                peer_secondary_short = peer_secondary_start &&
                                       event.button.timestamp - *peer_secondary_start <= SDL_MS_TO_NS( 180 );
                peer_secondary_start.reset();
            }
        } else if( event.button.button == SDL_BUTTON_LEFT && peer_secondary_start ) {
            // A combined press must not open a menu on release.
            peer_secondary_start = 0;
        }
    }
    // Camera gestures are consumed before the targeting input handler. All
    // other aiming input stays with the targeting panel.
    if( process_overhead_camera_event( event ) ) {
        return true;
    }
    if( aiming_input ) {
        if( !overhead_view && enabled && window && SDL_GetKeyboardFocus() == window ) {
            if( event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                event.button.button == SDL_BUTTON_MIDDLE ) {
                aiming::set_menu_open( !reticle_aim_menu );
                if( g ) {
                    g->invalidate_main_ui_adaptor();
                }
                return true;
            }
            if( event.type == SDL_EVENT_MOUSE_BUTTON_UP &&
                event.button.button == SDL_BUTTON_MIDDLE ) {
                return true;
            }
            if( !reticle_aim_menu ) {
                if( event.type == SDL_EVENT_MOUSE_MOTION ) {
                    yaw = std::remainder( yaw + event.motion.xrel * .4f, 360.f );
                    pitch = std::clamp( pitch + event.motion.yrel * .4f,
                                        third_person_view ? -55.f : -80.f,
                                        third_person_view ? 65.f : 80.f );
                    if( g ) {
                        g->invalidate_main_ui_adaptor();
                    }
                    return true;
                }
                if( third_person_view && event.type == SDL_EVENT_MOUSE_WHEEL ) {
                    third_distance = fp3d_camera::zoom_third_person_distance( third_distance, event.wheel.y );
                    if( g ) {
                        g->invalidate_main_ui_adaptor();
                    }
                    return true;
                }
                if( ( event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                      event.type == SDL_EVENT_MOUSE_BUTTON_UP ) &&
                    ( event.button.button == SDL_BUTTON_LEFT ||
                      event.button.button == SDL_BUTTON_RIGHT ) ) {
                    if( event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && reticle_aim_action.empty() ) {
                        reticle_aim_action = event.button.button == SDL_BUTTON_LEFT ? "FIRE" : "AIM";
                    }
                    return true;
                }
            }
        }
        return false;
    }
    sync_mouse();
    // F7 changes the picture only, leaving control bindings and the chosen 3D camera intact.
    if( in_world && world_input && window && SDL_GetKeyboardFocus() == window &&
        ( event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP ) &&
        event.key.key == SDLK_F7 && event.key.windowID == SDL_GetWindowID( window ) &&
        !( event.key.mod & ( SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT ) ) ) {
        if( event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat ) {
            toggle_render_mode();
        }
        return true;
    }
    if( event.type == SDL_EVENT_KEY_UP && highlight_keys.erase( event.key.key ) ) {
        return true;
    }
    if( world_pointer_input() && modern_overhead_context() && event.type == SDL_EVENT_KEY_DOWN ) {
        input_context profile( overhead() ? "FP3D" : "MODERN_2D", keyboard_mode::keycode );
        profile.register_action( "FP3D_HIGHLIGHT" );
        const bool modifier = event.key.key >= SDLK_LCTRL && event.key.key <= SDLK_RGUI;
        const auto key = modifier ? input_event( event.key.key, input_event_t::keyboard_code ) :
                         sdl_keysym_to_keycode_evt( event.key );
        if( profile.input_to_action( key ) == "FP3D_HIGHLIGHT" ||
            highlight_keys.count( event.key.key ) ) {
            highlight_keys.insert( event.key.key );
            return true;
        }
    }
    // F6 inside the 3D world switches between the eye camera and the overhead
    // camera. It is consumed here so the native settings window never opens
    // from the world; only the first press counts, so holding the key cannot
    // toggle repeatedly, and the toggle never advances world time.
    if( enabled && in_world && draw_permitted && window && SDL_GetKeyboardFocus() == window &&
        ( event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP ) ) {
        if( event.key.key == SDLK_F6 ) {
            if( event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat ) {
                toggle_camera();
            }
            return true;
        }
    }
    // Y is a presentation-only toggle, scoped to third-person gameplay.
    // Consume both edges and repeats so the native Y action never fires.
    if( third_person_view && in_world && world_input && captures_game_input() &&
        ( event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP ) &&
        event.key.key == SDLK_Y &&
        !( event.key.mod & ( SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT ) ) ) {
        if( event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat ) {
            if( third_camera_locked ) {
                player_location.preserve_heading( camera_pose( SDL_GetTicks() ).yaw, SDL_GetTicks() );
            }
            third_camera_locked = !third_camera_locked;
            add_msg( m_info, third_camera_locked ? fp3d_ui::text( "Third-person: camera locked to character facing (Y to toggle)", "第三人称：视角锁定，人物跟随镜头转向（Y 切换）" ) :
                     fp3d_ui::text( "Third-person: free look, character facing stays fixed (Y to toggle)", "第三人称：自由观察，人物不随镜头转向（Y 切换）" ) );
        }
        return true;
    }
    // Overhead view: a free cursor replaces mouse look. The wheel and the middle
    // button belong to the camera; left/right clicks are handed to the native
    // dispatcher, which resolves them against the pointer pick instead of the
    // (undrawn) 2D terrain window. Wheel and drag never reach inventory, attack
    // or auto-travel.
    const bool overhead_world = overhead_view && enabled && world_input && draw_permitted && window &&
                                SDL_GetKeyboardFocus() == window;
    if( overhead_world || modern_2d_input() ) {
        if( event.type == SDL_EVENT_MOUSE_MOTION ) {
            camera_drag.move( point( event.motion.x, event.motion.y ) );
            if( overhead_world && event.motion.windowID == SDL_GetWindowID( window ) &&
                ( event.motion.state & SDL_BUTTON_RMASK ) ) {
                // Native MOUSE_MOVE opens liveview and redraws/captures the map.
                // Right-drag is a camera gesture, including its threshold phase.
                return true;
            }
        }
        if( ( event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP ) &&
            event.button.windowID == SDL_GetWindowID( window ) &&
            event.button.button == SDL_BUTTON_RIGHT ) {
            const point cursor( event.button.x, event.button.y );
            update_pointer( cursor.x, cursor.y );
            if( event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ) {
                if( overhead_world && fp3d_interaction::direction_selection_pending() ) {
                    fp3d_interaction::cancel_direction_selection();
                    camera_drag.cancel();
                    return true;
                }
                if( pointer.inside ) {
                    camera_drag.begin( cursor, SDL_GetTicks() );
                }
                return true;
            }
            const bool click = camera_drag.release_at( cursor );
            if( overhead_world ) {
                reset_pointer_room();
                input_context world( "DEFAULTMODE", keyboard_mode::keycode );
                world.register_action( action_ident( ACTION_SEC_SELECT ) );
                const auto bound = [&]( MouseInput button ) {
                    return world.input_to_action( input_event( button, input_event_t::mouse ) ) ==
                           action_ident( ACTION_SEC_SELECT );
                };
                if( click && pointer.inside &&
                    ( bound( MouseInput::RightButtonPressed ) || bound( MouseInput::RightButtonReleased ) ) ) {
                    secondary_select_tile = overhead_context_target();
                    secondary_select_pending = secondary_select_tile.has_value();
                    secondary_select_mouse = cursor;
                }
                return true;
            }
            return !click;
        }
    }
    const bool keyboard_edge = event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP;
    // Camera shortcuts above still belong to the compositor. Other guest
    // keys must reach ImGui; local-world gestures cannot dispatch peer actions.
    if( peer_session && !peer_modal && keyboard_edge ) {
        return false;
    }
    const bool driving = modern_2d && world_pointer_input() && keyboard_edge &&
                         fp3d_input::vehicle_controls();
    // Driving used to dispatch E directly, bypassing the hold gesture.
    // Keep E short/long distinct only in the reticle cameras.
    if( driving && !overhead_view && enabled && captures_game_input() ) {
        const auto key = sdl_keysym_to_keycode_evt( event.key );
        if( fp3d_input::context().input_to_action( key ) == "FP3D_INTERACT" ) {
            if( event.type == SDL_EVENT_KEY_DOWN && event.key.repeat ) { return true; }
            if( fp3d_input::world_gestures().event( key, event.type == SDL_EVENT_KEY_DOWN,
                    SDL_GetTicks() ) ) { return true; }
            return true;
        }
    }
    if( driving && ( event.key.key == SDLK_E || event.key.key == SDLK_Q ||
                     ( event.key.key == SDLK_H && !( event.key.mod & ( SDL_KMOD_SHIFT |
                             SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI ) ) ) ) ) {
        return event.type == SDL_EVENT_KEY_UP || event.key.repeat;
    }
    if( modern_2d_input() && keyboard_edge ) {
        const auto key = sdl_keysym_to_keycode_evt( event.key );
        const auto command = fp3d_input::modern_2d_context().input_to_action( key );
        if( ( !driving && command == "FP3D_INTERACT" ) || command == "FP3D_RELOAD" ||
            event.type == SDL_EVENT_KEY_UP ) {
            if( event.type == SDL_EVENT_KEY_DOWN && event.key.repeat ) {
                return true;
            }
            if( fp3d_input::world_gestures().event( key, event.type == SDL_EVENT_KEY_DOWN,
                    static_cast<unsigned>( SDL_NS_TO_MS( event.key.timestamp ) ), fp3d_input::mode::modern_2d ) ) {
                return true;
            }
        }
    }
    // A lone modifier press never reaches the native dispatcher (the SDL bridge
    // drops it so it cannot act as both a modifier and a command). A 3D profile
    // may still bind one to a command - run/walk on Shift, the status panel on
    // Alt - so hand those to the gesture queue ourselves. Keys the profile does
    // not bind stay untouched, and the key-up edge only closes the hold state.
    if( modern_2d && captures_game_input() &&
        ( event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP ) &&
        ( event.key.key == SDLK_LSHIFT || event.key.key == SDLK_RSHIFT ||
          event.key.key == SDLK_LCTRL || event.key.key == SDLK_RCTRL ||
          event.key.key == SDLK_LALT || event.key.key == SDLK_RALT ) ) {
        const input_event modifier_key( event.key.key, input_event_t::keyboard_code );
        const auto command = fp3d_input::context().input_to_action( modifier_key );
        if( command != "ERROR" && ( !overhead_world || command == "FP3D_RUN" ) ) {
            if( command == "FP3D_RUN" && event.type == SDL_EVENT_KEY_DOWN ) {
                const bool shift = event.key.key == SDLK_LSHIFT || event.key.key == SDLK_RSHIFT;
                if( event.key.repeat || ( shift && ( event.key.mod & ( SDL_KMOD_CTRL | SDL_KMOD_ALT |
                                                     SDL_KMOD_GUI ) ) ) ) {
                    return true;
                }
            }
            if( fp3d_input::world_gestures().event( modifier_key,
                    event.type == SDL_EVENT_KEY_DOWN, SDL_GetTicks() ) ) {
                return true;
            }
        }
    }
    if( overhead_world ) {
        if( event.type == SDL_EVENT_TEXT_INPUT && event.text.text &&
            event.text.text[0] && !event.text.text[1] ) {
            const auto command = fp3d_input::context().input_to_action( input_event(
                                     static_cast<unsigned char>( event.text.text[0] ), input_event_t::keyboard_code ) );
            if( command == "FP3D_INTERACT" || ( modern_2d && command == "FP3D_RELOAD" ) ) {
                return true; // Do not dispatch the consumed physical key again as native text.
            }
        }
        // Use the existing short/long interact gesture with the free cursor,
        // before ordinary keyboard actions fall through to native examine.
        if( event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP ) {
            const auto key = sdl_keysym_to_keycode_evt( event.key );
            const std::string command = fp3d_input::context().input_to_action( key );
            if( event.type == SDL_EVENT_KEY_DOWN && event.key.repeat && command == "FP3D_FIRE_MODE" ) {
                return true;
            }
            if( event.type == SDL_EVENT_KEY_UP || ( !driving && command == "FP3D_INTERACT" ) ||
                ( modern_2d && command == "FP3D_RELOAD" ) ) {
                if( event.type == SDL_EVENT_KEY_DOWN && event.key.repeat ) { return true; }
                if( fp3d_input::world_gestures().event( key, event.type == SDL_EVENT_KEY_DOWN,
                    static_cast<unsigned>( SDL_NS_TO_MS( event.key.timestamp ) ) ) ) {
                    return true;
                }
            }
        }
        if( event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP ) {
            update_pointer( event.button.x, event.button.y );
        }
        return false;
    }
    // Gameplay uses key codes. Discard delayed composition/text messages so
    // an IME prefix cannot become a second game command after capture starts.
    if( captures_game_input() || modern_2d_input() ) {
        if( event.type == SDL_EVENT_TEXT_INPUT || event.type == SDL_EVENT_TEXT_EDITING ) {
            return true;
        }
#if defined(SDL_HINT_IME_SUPPORT_EXTENDED_TEXT)
        if( event.type == SDL_EVENT_TEXT_EDITING_EXT ) {
            SDL_free( event.editExt.text );
            return true;
        }
#endif
    }
    if( third_person_view && event.type == SDL_EVENT_MOUSE_WHEEL && captures_game_input() ) {
        third_distance = fp3d_camera::zoom_third_person_distance( third_distance, event.wheel.y );
        return true;
    }
    if( event.type == SDL_EVENT_MOUSE_MOTION && !fp3d_hud::displayed_work_offer && captures_game_input() ) {
        yaw += event.motion.xrel * 0.4f;
        yaw = std::remainder( yaw, 360.0f );
        pitch = std::clamp( pitch + event.motion.yrel * 0.4f,
                            third_person_view ? -55.f : -80.f, third_person_view ? 65.f : 80.f );
        return true;
    }
    if( captures_game_input() && modern_2d && ( event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP ) ) {
        auto key = sdl_keysym_to_keycode_evt( event.key );
        if( event.key.key == SDLK_LSHIFT || event.key.key == SDLK_LCTRL ||
            event.key.key == SDLK_LALT || event.key.key == SDLK_RSHIFT ||
            event.key.key == SDLK_RCTRL || event.key.key == SDLK_RALT ) {
            key = input_event( event.key.key, input_event_t::keyboard_code );
        }
        if( event.type == SDL_EVENT_KEY_DOWN && event.key.repeat ) {
            const auto command = fp3d_input::context().input_to_action( key );
            if( command != "ERROR" && command != "FP3D_FORWARD" && command != "FP3D_BACKWARD" &&
                command != "FP3D_LEFT" && command != "FP3D_RIGHT" && command != "FP3D_WAIT" ) {
                return true;
            }
        }
        if( ( !driving || fp3d_input::context().input_to_action( key ) != "FP3D_INTERACT" ) &&
            fp3d_input::world_gestures().event( key, event.type == SDL_EVENT_KEY_DOWN,
                    static_cast<unsigned>( SDL_NS_TO_MS( event.key.timestamp ) ) ) ) {
            return true;
        }

    }
    if( construction_input && overhead_view &&
        ( event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP ) &&
        event.button.button == SDL_BUTTON_RIGHT ) {
        update_pointer( event.button.x, event.button.y );
        return false;
    }
    if( peer_session && !peer_modal && ( event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                                        event.type == SDL_EVENT_MOUSE_BUTTON_UP ) &&
        ( event.button.button == SDL_BUTTON_LEFT || event.button.button == SDL_BUTTON_RIGHT ) ) {
        return false;
    }
    if( captures_game_input() && ( event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                                   event.type == SDL_EVENT_MOUSE_BUTTON_UP ) ) {
        if( modern_2d ) {
            fp3d_input::world_gestures().mouse_button( event.button.button,
                    event.type == SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_GetTicks() );
        }
        return true; // Never let a world click become native 2D auto-travel.
    }
    return false;
}

#if defined(_WIN32)
bool native_editor_active()
{
    return active_input_category == "STRING_INPUT" || active_input_category == "STRING_EDITOR" ||
           active_input_category == "HELP_KEYBINDINGS";
}
#endif

bool menu_text_input()
{
    return ( panel_input || dialogue_input ) && survival_menu_available() &&
           ImGui::GetCurrentContext() && ImGui::GetIO().WantTextInput;
}

bool captures_game_input()
{
    return !realtime_panel_input && !preloading_iris && requested() && available && enabled &&
           draw_permitted && !aiming_input &&
           !curtain_peek &&
           latest_scene && window &&
           SDL_GetKeyboardFocus() == window;
}

bool view_3d()
{
    return requested() && enabled;
}

bool world_projectile_animations( bool continuous )
{
    return view_3d() && ( in_world || ( peer_session && continuous ) ) && ( continuous || !overhead() );
}

void queue_world_projectile( std::vector<tripoint_abs_ms> path, fp3d_projectile_fx::kind type,
                             bool continuous, const fp3d_projectile_fx::trace_offsets &offsets )
{
    const bool tracer = fp3d_projectile_fx::uses_tracer( type, !view_3d() || overhead() );
    if( path.size() < 2 || ( !tracer && !world_projectile_animations( continuous ) ) ) {
        return;
    }
    // A busy simulation step must not use up the title tracer's lifetime
    // before it can be captured. Begin that clock on its first draw.
    const bool demo = is_native_menu_demo_worker();
    const bool live = continuous && !demo;
    // Low frame rates must still show the resolved ray at least once.
    const auto start = live && !fp3d_projectile_fx::firearm_trace( type ) ?
                       std::optional<Uint64>( SDL_GetTicks() ) : std::nullopt;
    const auto enqueue = [&]( std::vector<tripoint_abs_ms> run,
                              const fp3d_projectile_fx::trace_offsets &ends ) {
        if( world_projectiles.size() == fp3d_projectile_fx::limit ) {
            world_projectiles.erase( world_projectiles.begin() );
        }
        world_projectiles.push_back( { std::move( run ), type, start, live, ends } );
    };
    const bool gunshot = live && fp3d_projectile_fx::firearm_trace( type );
    if( ( !tracer && !gunshot && !fp3d_projectile_fx::monster_trace( type ) ) || peer_session ) {
        // The server already split guest paths according to the guest's vision.
        enqueue( std::move( path ), offsets );
        return;
    }
    if( !g || test_mode || ( !demo && ( !in_world || get_avatar().is_blind() ) ) ) {
        return;
    }
    map &here = reality_bubble();
    const auto &viewer = get_avatar();
    const bool perspective_shot = gunshot && view_3d() && !overhead();
    fp3d_projectile_fx::visible_runs( path, [&]( const tripoint_abs_ms &p ) {
        return ( perspective_shot || p.z() == viewer.pos_abs().z() ) && here.inbounds( p ) &&
               ( demo || viewer.sees( here, here.get_bub( p ) ) );
    }, [&]( size_t first, size_t last ) {
        enqueue( { path.begin() + first, path.begin() + last + 1 },
                 offsets.clipped( first == 0, last + 1 == path.size() ) );
    } );
}

bool overhead()
{
    return requested() && enabled && visual_overhead();
}

fp3d_camera::view_mode preferred_camera()
{
    return overhead_view ? fp3d_camera::view_mode::overhead :
           third_person_view ? fp3d_camera::view_mode::third_person : fp3d_camera::view_mode::first_person;
}

void set_placement_picker( bool open )
{
    placement_picker = open;
    const bool active = open && view_3d();
    if( placement_view == active ) {
        return;
    }
    const unsigned now = SDL_GetTicks();
    if( !overhead_view && latest_scene && active ) {
        const auto from = camera_pose( now );
        transition_origin = latest_scene->origin;
        camera_transition.start( from, now );
        transition_third = transition_overhead = false;
    } else if( !active ) {
        camera_transition.reset();
    }
    placement_view = active;
    // A blocked guest or a turn-based panel normally reuses a frozen frame.
    // Submit the original camera once more when leaving the picker.
    restore_placement_frame = !active && in_world && view_3d();
    pending_gpu_view.reset();
    gpu_world_qa_pending.reset();
    if( gpu_live_world ) {
        gpu_live_world->invalidate_iris_camera_history();
    }
    if( g && !peer_session ) {
        g->invalidate_main_ui_adaptor();
    }
}

bool placement_input_active()
{
    return placement_picker;
}

bool placement_input_owns( const SDL_Event &event, unsigned window_id )
{
    if( !placement_input_active() || !window_id ) {
        return false;
    }
    switch( event.type ) {
        case SDL_EVENT_MOUSE_MOTION:
            return event.motion.windowID == window_id;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            return event.button.windowID == window_id;
        case SDL_EVENT_MOUSE_WHEEL:
            return event.wheel.windowID == window_id;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            return event.key.windowID == window_id &&
                   ( event.key.key == SDLK_ESCAPE || event.key.key == SDLK_TAB );
        default:
            return false;
    }
}

bool placement_view_ready()
{
    const auto &frame = gpu_views.target_view();
    return placement_view && frame && frame->placement && !frame->camera_transition;
}

void toggle_camera()
{
    set_camera_mode( fp3d_camera::next_view_mode( preferred_camera() ) );
}

void set_camera_mode( fp3d_camera::view_mode mode )
{
    if( !requested() || !enabled || preferred_camera() == mode ) {
        return;
    }
    const unsigned now = SDL_GetTicks();
    const auto from = camera_pose( now );
    transition_origin = latest_scene ? latest_scene->origin : tripoint_abs_ms::zero;
    camera_transition.start( from, now );
    // Discard an unsubmitted pose and invalidate the previous camera history
    // even when a quick second F6 keeps the same visual overhead flag.
    pending_gpu_view.reset();
    gpu_world_qa_pending.reset();
    if( gpu_live_world ) {
        gpu_live_world->invalidate_iris_camera_history();
    }
    transition_redraw_pending = true;
    transition_overhead = overhead_view || mode == fp3d_camera::view_mode::overhead;
    transition_third = third_person_view || mode == fp3d_camera::view_mode::third_person;
    if( overhead_view && mode == fp3d_camera::view_mode::third_person ) {
        yaw = orbit_camera.azimuth;
        pitch = 12.f;
    }
    player_melee_facing = {};
    overhead_view = mode == fp3d_camera::view_mode::overhead;
    third_person_view = mode == fp3d_camera::view_mode::third_person;
    if( third_person_view ) {
        pitch = std::clamp( pitch, -55.f, 65.f );
        third_boom_tick = 0;
        third_boom_length = third_distance;
    }
    camera_drag.cancel();
    overhead_pan = {};
    reset_pointer_room();
    // One physical press must leave no half-finished input behind in either
    // direction, and the old pointer pick may never be reused as a target.
    orbit_dragging = false;
    pointer.inside = false;
    secondary_select_pending = false;
    secondary_select_tile.reset();
    dispatched_secondary_tile.reset();
    fp3d_input::world_gestures().cancel();
    fp3d_interaction::cancel_direction_selection();
    held_swing.reset();
    swing_pending = false;
    accepted_walk.reset();
    sync_mouse();
    // The overhead camera needs the cut snapshot (and vice versa), so ask for a
    // fresh native frame instead of flashing the previous one.
    ui_manager::invalidate_all_ui_adaptors();
    if( g ) {
        g->mark_main_ui_adaptor_resize();
    }
}

bool default_view_3d()
{
    const char *start_active = std::getenv( "CDDA_FP3D_START_ACTIVE" );
    return available && ( start_active ? env_enabled( "CDDA_FP3D_START_ACTIVE" ) : requested() );
}

bool default_modern_controls( bool three_d )
{
    return three_d || !available;
}

bool preferred_overhead()
{
    return overhead_view;
}

std::string saved_view_mode()
{
    return enabled ? ( overhead_view ? "overhead" : third_person_view ? "third_person" : "first_person" ) : "2d";
}

void restore_view_mode( const std::string &mode )
{
    if( !requested() ) {
        return;
    }
    // Missing/unknown values retain the configured rendering preference, but
    // must never inherit another character's overhead camera in this session.
    const bool known = mode == "2d" || mode == "first_person" || mode == "overhead" || mode == "third_person";
    overhead_view = mode == "overhead";
    third_person_view = mode == "third_person";
    third_camera_locked = true;
    third_distance = fp3d_camera::third_default_distance;
    third_boom_length = third_distance;
    third_boom_tick = 0;
    const std::string configured_view = get_option<std::string>( "FP3D_VIEW" );
    apply_modes( configured_view == "2d" ? false : known ? mode != "2d" : enabled, modern_2d );
}

void apply_world_entry_preferences()
{
    const std::string configured_view = get_option<std::string>( "FP3D_VIEW" );
    const std::string configured_keys = get_option<std::string>( "FP3D_CONTROLS" );
    const bool three_d = configured_view == "3d" || ( configured_view == "auto" && enabled );
    const bool modern = configured_keys == "modern" ||
                        ( configured_keys == "auto" && default_modern_controls( three_d ) );
    apply_modes( three_d, modern );
}

float movement_heading()
{
    // WASD stays relative to the screen after orbiting with the middle button.
    return heading();
}

float aim_camera_pitch()
{
    return pitch;
}

void set_realtime_player_position( double x, double y, int z,
                                   const std::array<float, 2> &direction, bool running, bool crouching )
{
    realtime_player_position = continuous_player_position{ x, y, z };
    if( !player_motion.death && ( direction[0] != 0.f || direction[1] != 0.f ) ) {
        using action = fp3d_player_model::player_action;
        const auto mode = crouching ? action::crouch_walk : running ? action::run : action::walk;
        player_motion.step = fp3d_player_model::successful_step{ SDL_GetTicks(), mode, direction };
    }
}

static void confirm_display_seat( const fp3d_snapshot::scene_snapshot &scene, unsigned now )
{
    if( scene.rider ) {
        // Native turn authority stays in CDDA. Rotate only the *display*
        // heading by the confirmed difference so free mouse-look remains.
        // The overhead camera has its own azimuth, so the delta is tracked but
        // not applied there.
        const float delta = boarded_camera.confirm( *scene.rider, now );
        if( !overhead_view ) {
            yaw = std::remainder( yaw + delta, 360.0f );
        }
    } else {
        boarded_camera.reset();
    }
}

static void update_local_motion( std::uint64_t tick, double fraction, unsigned now )
{
    if( latest_scene && local_motion.apply( *latest_scene, tick, fraction ) ) {
        // Picking and the rendered geometry must see the same offsets.
        // Tile-based Iris light propagation and the material atlas stay valid.
        latest_scene->render_generation = ++published_generation;
        if( latest_scene->rider && latest_scene->rider->continuous ) {
            confirm_display_seat( *latest_scene, now );
        }
    }
}

void set_realtime_scene_time( std::uint64_t tick, double fraction, bool reset )
{
    if( reset || !view_3d() ) {
        if( motion_tick ) {
            update_local_motion( *motion_tick, 1.0, SDL_GetTicks() );
            local_motion = {};
            motion_tick.reset();
        }
        if( !view_3d() ) {
            return;
        }
    }
    motion_tick = tick;
    motion_fraction = fraction;
}

void clear_realtime_player_position()
{
    motion_tick.reset();
    local_motion = {};
    if( realtime_player_position ) {
        player_motion.step.reset();
    }
    realtime_player_position.reset();
}

void set_realtime_aim_steadiness( std::optional<float> value, bool weapon_raised )
{
    realtime_aim_steadiness = value;
    realtime_weapon_raised = weapon_raised;
}

float overhead_azimuth()
{
    return orbit_camera.azimuth;
}

float overhead_distance()
{
    return orbit_camera.distance;
}

static bool visible_pointer_monster( const fp3d_targeting::target &target )
{
    if( peer_session || !g || target.type != fp3d_targeting::kind::creature ) { return false; }
    const auto p = get_map().get_bub( target.position );
    if( !get_map().inbounds( p ) ) { return false; }
    const Creature *critter = target.creature_entity_id ? fp3d_interaction::context_creature( target ) :
                              get_creature_tracker().creature_at( p, true );
    return critter && critter->is_monster() && !critter->is_dead_state() &&
           get_avatar().sees( get_map(), *critter );
}

bool world_pointer_input()
{
    return world_input && window && SDL_GetKeyboardFocus() == window;
}

std::optional<tripoint_abs_ms> pointer_monster( bool fresh )
{
    if( !overhead() || !world_pointer_input() || !latest_scene || !pointer.inside || !draw_permitted ||
        latest_scene->origin != get_avatar().pos_abs() ) { return std::nullopt; }
    const auto frame = targeting_view();
    if( !frame ) { return std::nullopt; }
    const auto target = pointing_target( frame->camera, frame->aspect, frame->pointer_reach,
                        frame->structure_opacity, fresh );
    return target && visible_pointer_monster( *target ) ?
           std::optional<tripoint_abs_ms>( target->position ) : std::nullopt;
}

std::optional<tripoint_abs_ms> pointer_tile()
{
    if( !overhead_view || !latest_scene || !pointer.inside || !draw_permitted ) {
        return std::nullopt;
    }
    // Same camera, same snapshot, same storey as the frame the player is
    // looking at. Only natively visible, non-facade cells can be produced.
    const auto frame = targeting_view();
    if( !frame ) {
        return std::nullopt;
    }
    const auto &pose = frame->camera;
    const auto target = pointing_target( pose, frame->aspect, frame->pointer_reach, frame->structure_opacity );
    if( target && target->position.z() == latest_scene->origin.z() && overhead_tile_visible( target->position ) ) {
        return target->position;
    }
    // A facade or another storey's roof may be the first mesh hit. The tile
    // menu still needs a map square on the player's floor, rather than silently
    // dropping the right-click. Unproject onto that floor and keep the same
    // snapshot visibility gate; this never invents an unseen destination.
    const auto floor = fp3d_camera::pointer_floor( pose, frame->aspect, pointer.ndc_x, pointer.ndc_y );
    if( !floor ) { return std::nullopt; }
    const tripoint_abs_ms position = latest_scene->origin + tripoint_rel_ms(
                                        static_cast<int>( std::floor( ( *floor )[0] + .5f ) ),
                                        static_cast<int>( std::floor( ( *floor )[1] + .5f ) ), 0 );
    return overhead_tile_visible( position ) ? std::optional<tripoint_abs_ms>( position ) : std::nullopt;
}

static bool presented_tile_visible( const tripoint_abs_ms &position )
{
    if( !latest_scene || position.z() != latest_scene->origin.z() ||
        ( !peer_session && ( !g || latest_scene->origin != get_avatar().pos_abs() ) ) ) {
        return false;
    }
    // The index belongs to the current snapshot and is shared by nearby queries.
    static fp3d_cell_index cells;
    static std::optional<unsigned> generation;
    if( generation != latest_scene->render_generation ) {
        cells.rebuild( latest_scene->cells );
        generation = latest_scene->render_generation;
    }
    const auto *tile = cells.get( position );
    return tile && tile->known == fp3d_snapshot::knowledge::visible && !tile->exterior_only;
}

bool overhead_tile_visible( const tripoint_abs_ms &position )
{
    return overhead() && presented_tile_visible( position );
}

std::optional<fp3d_targeting::target> overhead_context_target()
{
    const auto position = pointer_tile();
    if( !position ) {
        return std::nullopt;
    }
    // Keep the actual ray hit for both observers. The cutaway fallback can
    // choose a different component (for example the seat below an opaque roof).
    auto picked = interaction_target();
    if( picked && picked->position == *position ) {
        return picked;
    }
    if( peer_session ) {
        return fp3d_targeting::cutaway_tile_target( *latest_scene, *position );
    }
    const auto frame = targeting_view();
    if( frame && frame->structure_opacity < 1.f ) {
        return fp3d_targeting::cutaway_tile_target( *latest_scene, *position );
    }
    const map &here = get_map();
    return fp3d_interaction::tile_target( here.get_bub( *position ), get_avatar(), here );
}

bool modern_overhead_context()
{
    return controls() == fp3d_input::mode::modern_2d || ( overhead() && modern_2d );
}

bool vehicle_status_popup_open()
{
    return vehicle_status_popup;
}

void set_vehicle_status_popup( bool open )
{
    vehicle_status_popup = open;
    if( g ) { g->invalidate_main_ui_adaptor(); }
}

bool has_time_controls()
{
    return uses_hud() && ( !view_3d() || overhead() );
}

bool submit_hud_command( fp3d_hud::command command )
{
    if( world_pointer_input() && uses_hud() && draw_permitted ) {
        hud_command = command;
        return true;
    }
    return false;
}

std::optional<fp3d_hud::command> take_hud_command()
{
    return std::exchange( hud_command, std::nullopt );
}

std::string pending_hud_input()
{
    switch( hud_command.value_or( fp3d_hud::command::cancel_activity ) ) {
        case fp3d_hud::command::vehicle_control: return action_ident( ACTION_CONTROL_VEHICLE );
        case fp3d_hud::command::vehicle_devices: return "FP3D_VEHICLE_DEVICES";
        case fp3d_hud::command::wait:
        case fp3d_hud::command::wait_five: return action_ident( ACTION_WAIT );
        case fp3d_hud::command::sleep: return action_ident( ACTION_SLEEP );
        case fp3d_hud::command::vehicle_ascend:
        case fp3d_hud::command::vehicle_descend:
        case fp3d_hud::command::stop_waiting:
        case fp3d_hud::command::work_speed:
        case fp3d_hud::command::cancel_activity: return {};
    }
    return {};
}

std::optional<fp3d_targeting::target> cursor_context_target()
{
    if( overhead() ) {
        return overhead_context_target();
    }
    if( get_creature_tracker().continuous_projection() ) {
        const auto targets = fp3d_interaction::pointer_targets( get_avatar(), get_map() );
        return targets.empty() ? std::nullopt : std::optional<fp3d_targeting::target>( targets.front() );
    }
    const auto tile = modern_2d_pointer_tile();
    return tile ? fp3d_interaction::tile_target( *tile, get_avatar(), get_map() ) : std::nullopt;
}

bool peer_secondary_held()
{
    if( overhead_view && peer_secondary_start && *peer_secondary_start != 0 &&
        SDL_GetTicksNS() - *peer_secondary_start <= SDL_MS_TO_NS( 180 ) ) {
        const auto *peer = fp3d_multiplayer::peer_view::presented;
        if( peer && ( peer->throwing || !peer->reach_weapon.empty() ) ) {
            return false;
        }
    }
    return peer_secondary_start.has_value();
}

bool peer_secondary_click()
{
    return peer_secondary_short;
}

bool take_secondary_select( point *mouse )
{
    if( !secondary_select_pending ) {
        return false;
    }
    secondary_select_pending = false;
    if( !overhead_view || !draw_permitted || !secondary_select_tile ) {
        secondary_select_tile.reset();
        return false;
    }
    // Later motion, releases and camera frames must not change this click.
    dispatched_secondary_tile = secondary_select_tile;
    secondary_select_tile.reset();
    if( mouse ) { *mouse = secondary_select_mouse; }
    return true;
}

std::optional<fp3d_targeting::target> take_secondary_select_target()
{
    const auto target = dispatched_secondary_tile;
    dispatched_secondary_tile.reset();
    return target;
}

void apply_modes( bool three_d, bool modern )
{
    turn_redraw_request.satisfied();
    camera_transition.reset();
    transition_redraw_pending = false;
    camera_drag.cancel();
    overhead_pan = {};
    reset_pointer_room();
    if( enabled != ( three_d && available ) ) {
        world_projectiles.clear();
    }
    enabled = three_d && available;
    player_melee_facing = {};
    if( gpu_live_world && !enabled ) {
        horizons.clear();
        gpu_live_world->hide();
        pending_gpu_view.reset();
        gpu_views.clear();
        gpu_world_qa_pending.reset();
    }
    if( in_world && g && modern_2d != modern ) {
        // Keep the original control profile on its own native zoom level.
        const int previous = g->get_zoom();
        g->set_zoom( parked_2d_zoom );
        parked_2d_zoom = previous;
    }
    modern_2d = modern;
    fp3d_input::world_gestures().cancel();
    fp3d_interaction::cancel_direction_selection();
    ui_manager::invalidate_all_ui_adaptors();
    if( g ) {
        g->mark_main_ui_adaptor_resize();
    }
    camera.reset();
    boarded_camera.reset();
    held_swing.reset();
    swing_pending = false;
    orbit_dragging = false;
    pointer.inside = false;
    secondary_select_pending = false;
    secondary_select_tile.reset();
    dispatched_secondary_tile.reset();
    if( latest_scene ) {
        const unsigned now = SDL_GetTicks();
        camera.confirm( latest_scene->origin, now, false, true );
        if( latest_scene->rider ) {
            boarded_camera.confirm( *latest_scene->rider, now );
        }
    }
    sync_mouse();
}

bool toggle_render_mode()
{
    if( !requested() || !available ) {
        return false;
    }
    apply_modes( !enabled, modern_2d );
    return true;
}

void cycle_mode()
{
    const auto next = fp3d_input::next_mode( controls() );
    apply_modes( next == fp3d_input::mode::first_person_3d,
                 next != fp3d_input::mode::original_2d );
    ++toggles;
}

fp3d_input::mode controls()
{
    return !requested() || !modern_2d ? fp3d_input::mode::original_2d :
           enabled ? fp3d_input::mode::first_person_3d : fp3d_input::mode::modern_2d;
}

bool modern_2d_input()
{
    return controls() == fp3d_input::mode::modern_2d && world_input && window &&
           SDL_GetKeyboardFocus() == window;
}

bool right_camera_dragging()
{
    const bool live = overhead() && ( peer_session || realtime_player_position );
    return !modern_reach::active() && ( live ? camera_drag.realtime_dragging() :
                                        camera_drag.dragging( SDL_GetTicks() ) );
}

void set_curtain_peek( std::optional<tripoint_abs_ms> position, const point &direction )
{
    curtain_peek = position;
    curtain_direction = direction;
    if( !position ) {
        latest_scene.reset();
        world_sprite_steps.reset();
        world_creature_steps.reset();
        pending_gpu_view.reset();
        gpu_world_qa_pending.reset();
        gpu_views.clear();
        // Keep displaying the last 3D texture until the restored camera submits a frame.
    }
    sync_mouse();
    if( g ) {
        g->invalidate_main_ui_adaptor();
    }
}

bool survival_menu_available()
{
    // Shared menus follow the game session, not the camera or movement bindings.
    return requested() && ( ( ( available || gpu_2d_available ) && ( in_world || turn_based() ) ) ||
                             ( uses_hud() && ImGui::GetCurrentContext() && in_world ) );
}

bool modern_2d_world()
{
    return in_world && controls() == fp3d_input::mode::modern_2d && ( available || gpu_2d_available );
}

bool modern_2d_overlay_open()
{
    return controls() == fp3d_input::mode::modern_2d && overlay_input;
}

bool context_dropdown_open()
{
    return context_dropdown;
}

bool uses_hud()
{
    // Keyboard profiles choose bindings. Only the UI preference selects the
    // interface, including when the settings dialog reads back the active style.
    if( !requested() ) {
        return false;
    }
    const auto style = get_option<std::string>( "FP3D_UI_STYLE" );
    return style == "hud" || ( style == "auto" && view_3d() );
}

void publish_hud( fp3d_hud::data hud )
{
    latest_2d_hud = std::move( hud );
}

bool covers_map( const tripoint_abs_ms &center )
{
    return !curtain_peek && active() && latest_scene && latest_scene->origin == center &&
           ( !gpu_live_world || gpu_live_world->texture() );
}

bool active()
{
    return available && enabled && ( preloading_iris || draw_permitted || curtain_peek.has_value() ||
                                     placement_view || restore_placement_frame );
}

bool turn_based()
{
    return available && enabled && latest_scene.has_value();
}

bool panel_input_active()
{
    return panel_input;
}

bool realtime_panel_active()
{
    return realtime_panel_input;
}

scoped_native_modal_hud::scoped_native_modal_hud( bool enable ) : previous( native_modal_hud )
{
    // An achievement can interrupt another dialog. Each scope owns its caller's
    // context, including the 2D guest viewport hosted by SAVE_BROWSER.
    if( enable && ( in_world || peer_session ) ) {
        restore = active_input_category;
    }
    native_modal_hud = previous || enable;
}

scoped_native_modal_hud::~scoped_native_modal_hud()
{
    native_modal_hud = previous;
    // A nested confirmation can consume the last input event before a long
    // activity. The realtime loop may not poll another DEFAULTMODE event.
    if( ( in_world || peer_session ) && !restore.empty() && restore != active_input_category ) {
        set_input_context( restore );
    }
}

bool native_modal_hud_active()
{
    return native_modal_hud;
}

void panel_pointer_input()
{
    panel_pointer_at = SDL_GetTicks();
}

bool needs_separate_ui_overlay()
{
    // Mouse-only ImGui redraws can move a tooltip without redrawing the native
    // world. Keep every in-game ImGui window out of that retained buffer,
    // including the Escape menu, whose context is not a dedicated FP3D panel.
    // A title popup must also stay separate: the backdrop can advance many
    // times while a modal waits for its next input event.
    return ( ( in_world || is_main_menu_demo_active() ) && ui_adaptor::has_imgui() ) ||
           turn_based() || panel_input ||
           aiming::active() || context_dropdown_open() || quick_wheel_input;
}

static bool player_model_view_ready()
{
    return in_world && turn_based() && gpu_live_world &&
           !get_option<std::string>( "FP3D_PLAYER_VRM" ).empty();
}

bool player_dialogue_view()
{
    return dialogue_input && player_dialogue_target && player_model_view_ready();
}

bool player_panel_view()
{
    return panel_input && player_panel_pose && player_model_view_ready();
}
std::array<int, 4> viewport_pixels()
{
    int width = 0, height = 0;
    if( renderer ) {
        SDL_GetCurrentRenderOutputSize( renderer, &width, &height );
    }
    return { static_cast<int>( viewport_x * width ), static_cast<int>( viewport_y * height ),
             static_cast<int>( viewport_width * width ), static_cast<int>( viewport_height * height ) };
}
namespace
{
std::optional<fp3d_scene::blueprint> construction_preview;
}
void set_blueprint( std::optional<fp3d_scene::blueprint> preview )
{
    construction_preview = std::move( preview );
    prepared_generation = 0;
}

void set_pickup_highlight( std::optional<pickup_highlight> source )
{
    if( !( pickup_source_highlight == source ) ) {
        pickup_source_highlight = std::move( source );
        ++pickup_revision;
        if( g && turn_based() ) {
            g->invalidate_main_ui_adaptor();
        }
    }
}

std::vector<std::string> hud_lines()
{
    if( player_motion.death || !uses_hud() ||
        ( !draw_permitted && !context_dropdown && !vehicle_status_popup &&
          !native_modal_hud_active() ) || aiming_input ||
        ( enabled ? !latest_scene.has_value() : !latest_2d_hud.has_value() ) ) {
        return {};
    }
    if( enabled && construction_preview ) {
        return { construction_preview->name, construction_preview->valid ?
                 fp3d_ui::text( "Can build here: E or left-click to confirm; Esc to cancel", "可建造：E / 左键确认；Esc 取消" ) : fp3d_ui::text( "Cannot build here. Select an adjacent tile; Esc to cancel.", "此格不可建造；请选择相邻格；Esc 取消" ) };
    }
    const auto &hud = enabled ? latest_scene->hud : *latest_2d_hud;
    std::vector<std::string> lines{ hud.status };
    if( enabled && latest_scene->rider ) {
        lines.push_back( latest_scene->rider->driver ?
                         fp3d_ui::text( "In vehicle: driving view (classic vehicle controls)", "车内：驾驶视角（CDDA 原版车辆控制）" ) :
                         fp3d_ui::text( "In vehicle: passenger view (classic controls)", "车内：乘坐视角（操作遵循 CDDA 原版）" ) );
    }
    if( fp3d_hud::navigation_enabled() && hud.navigation_heading ) {
        const float delta = std::remainder( *hud.navigation_heading - heading(), 360.0f );
        lines.push_back( fp3d_ui::text( "Destination", "目的地" ) + std::string( std::abs( delta ) < 15 ? fp3d_ui::text( "Ahead", "前方" ) : delta > 0 ?
                         fp3d_ui::text( "Turn right", "右转" ) : fp3d_ui::text( "Turn left", "左转" ) ) +
                         fp3d_ui::text( " / Overmap distance ", " / 大地图距离 " ) + std::to_string( hud.navigation_distance ) +
                         fp3d_ui::text( " / Level difference ", " / 楼层差 " ) + std::to_string( hud.navigation_z ) );
    }
    const auto &slots = hud.slots;
    lines.insert( lines.end(), slots.begin(), slots.end() );
    if( fp3d_input::world_gestures().expanded_hud() ) {
        const auto &expanded = hud.expanded;
        lines.insert( lines.end(), expanded.begin(), expanded.end() );
    }
    if( !overhead_view ) {
        if( const std::string selection = fp3d_interaction::direction_selection_hint(); !selection.empty() ) {
            lines.push_back( selection );
        }
    }
    if( !enabled || !modern_2d ) {
        return lines;
    }
    const auto target = interaction_target();
    const bool reachable = target && target->position.z() == latest_scene->origin.z() &&
                           square_dist( target->position, latest_scene->origin ) <= 1;
    if( overhead_view ) {
        lines.push_back( target && !reachable ?
                         fp3d_ui::text( "Target out of reach. Move closer and stay on the same level.", "目标超出触及范围 / 请靠近并保持同层" ) :
                         fp3d_ui::text( "F6 third-person / Scroll to zoom / Middle-drag to rotate / Right-click for tile actions / F5 mode settings", "F6 第三人称 / 滚轮缩放 / 中键拖动旋转 / 右键地块菜单 / F5 模式设置" ) );
        return lines;
    }
    lines.push_back( target && !reachable ? fp3d_ui::text( "Target out of reach. Move closer and stay on the same level.", "目标超出触及范围 / 请靠近并保持同层" ) :
                     fp3d_ui::text( "Tab survival menu / Q action wheel / Alt status / F6 top-down / F5 mode settings", "Tab 面板 / Q 行动轮盘 / Alt 状态 / F6 上帝视角 / F5 模式设置" ) );
    return lines;
}

const fp3d_hud::data &hud_data()
{
    static const fp3d_hud::data empty;
    return enabled ? ( latest_scene ? latest_scene->hud : empty ) :
           ( latest_2d_hud ? *latest_2d_hud : empty );
}

static bool interaction_available( const std::optional<fp3d_targeting::target> &target )
{
    if( !turn_based() || !draw_permitted || construction_preview ) { return false; }
    if( !target || target->position.z() != latest_scene->origin.z() ||
        square_dist( target->position, latest_scene->origin ) > 1 ) { return false; }
    // Native vehicle components use a separate mounted-part snapshot, not
    // terrain/context_entries' interactable cell list. This affects only
    // the E prompt: the real action still calls game-thread valid() and
    // rechecks native vehicle identity and interaction reach.
    if( target->type == fp3d_targeting::kind::vehicle ) {
        return std::any_of( latest_scene->vehicles.begin(), latest_scene->vehicles.end(),
        [&]( const fp3d_vehicle::vehicle_view &car ) {
            return target->vehicle_origin && car.origin == *target->vehicle_origin &&
                   std::any_of( car.parts.begin(), car.parts.end(), [&]( const auto &part ) {
                return part.index == target->vehicle_part &&
                       part.native_position == target->position && part.id == target->id;
            } );
        } );
    }
    return std::find( latest_scene->interactable.begin(), latest_scene->interactable.end(),
                      target->position ) != latest_scene->interactable.end();
}
const std::vector<fp3d_hud::data::message_entry> &target_details( std::string *icon )
{
    static const std::vector<fp3d_hud::data::message_entry> empty;
    if( icon ) { icon->clear(); }
    const bool tiled = !enabled && modern_overhead_context();
    if( !g || ( !turn_based() && !tiled ) || !draw_permitted || construction_preview ) {
        return empty;
    }
    static unsigned generation = 0;
    static std::optional<fp3d_targeting::target> previous;
    static std::vector<fp3d_hud::data::message_entry> lines;
    static uint64_t retain_until = 0;
    static uint64_t refresh_at = 0;
    static std::string sprite;
    const auto show = [&]() -> const std::vector<fp3d_hud::data::message_entry> & {
        if( icon ) { *icon = sprite; }
        return lines;
    };
    const auto forget = [&]() {
        previous.reset();
        lines.clear();
        retain_until = 0;
        return &empty;
    };
    const bool context_mode = modern_overhead_context();
    const auto target = context_mode ? cursor_context_target() : interaction_target();
    if( !target ) {
        // The pointer query can miss for a frame or two while the GPU view and
        // the captured snapshot hand over. Hold the last answer briefly instead
        // of blinking, then drop it so no stale text stays on screen.
        if( previous && !previous->creature_entity_id && !lines.empty() && SDL_GetTicks() < retain_until ) {
            return show();
        }
        return *forget();
    }
    if( target->origin != get_avatar().pos_abs() ) {
        return *forget();
    }
    const unsigned current_generation = tiled ? 0 : latest_scene->render_generation;
    const uint64_t now = SDL_GetTicks();
    if( generation != current_generation || !previous || ( tiled && now >= refresh_at ) ||
        target->position != previous->position || target->type != previous->type ||
        target->creature_entity_id != previous->creature_entity_id ||
        target->id != previous->id || target->vehicle_part != previous->vehicle_part ||
        target->vehicle_entity_id != previous->vehicle_entity_id ||
        target->vehicle_origin != previous->vehicle_origin ) {
        lines = fp3d_hud::inspect( get_avatar(), get_map(), *target );
        sprite.clear();
        if( context_mode && !lines.empty() ) {
            const avatar &you = get_avatar();
            const map &here = get_map();
            const auto tile = here.get_bub( target->position );
            // Keep target distance, not repeated key-binding instructions.
            lines.insert( lines.begin() + std::min<size_t>( 2, lines.size() ),
                          { string_format( _( fp3d_ui::text( "Distance: %d tiles", "距离 %d 格" ) ), square_dist( target->position, you.pos_abs() ) ),
                            c_light_gray } );
            const auto primary = target->creature_entity_id ? target : overhead() && latest_scene ?
                                 fp3d_targeting::cutaway_tile_target( *latest_scene, target->position ) :
                                 fp3d_interaction::tile_target( tile, you, here );
            sprite = primary && primary->type == fp3d_targeting::kind::creature ? primary->id :
                     ( target->type == fp3d_targeting::kind::vehicle ? "vp_" : "" ) + target->id;
        }
        // QA only (CDDA_FP3D_HINT_DEBUG=1): show which target won the pick and
        // why a creature line may be missing. Never enabled in normal play.
        if( std::getenv( "CDDA_FP3D_HINT_DEBUG" ) ) {
            const map &here = get_map();
            const Creature *who = target->creature_entity_id ? fp3d_interaction::context_creature( *target ) :
                                  here.inbounds( here.get_bub( target->position ) ) ?
                                  get_creature_tracker().creature_at( here.get_bub( target->position ) ) : nullptr;
            const std::string tag = string_format(
                                        "hint t=%d id=%s lines=%d who=%s sees=%d",
                                        static_cast<int>( target->type ), target->id, static_cast<int>( lines.size() ),
                                        who ? who->disp_name() : "-",
                                        who ? static_cast<int>( get_avatar().sees( here, *who ) ) : -1 );
            lines.insert( lines.begin(), { tag, c_light_cyan } );
        }
        previous = target;
        generation = current_generation;
        refresh_at = now + 200;
    }
    retain_until = SDL_GetTicks() + 200;
    return show();
}

bool interaction_available()
{
    if( ( overhead() || modern_overhead_context() ) && draw_permitted && !construction_preview && g ) {
        if( const auto target = cursor_context_target() ) {
            const map &here = get_map();
            const auto choices = fp3d_interaction::context_2d_entries( here.get_bub( target->position ),
                                 get_avatar(), here, &*target );
            return fp3d_interaction::default_context_entry( choices ) != nullptr;
        }
        return false;
    }
    return turn_based() && draw_permitted && !construction_preview &&
           interaction_available( interaction_target() );
}

std::string interaction_prompt()
{
    if( turn_based() && draw_permitted ) {
        const std::string selection = fp3d_interaction::direction_selection_hint();
        if( !selection.empty() ) { return selection; }
    }
    const bool live_camera = !peer_session && g && view_3d() &&
                             get_creature_tracker().continuous_projection();
    bool talk = false;
    if( !peer_session && g && view_3d() && turn_based() && draw_permitted && !construction_preview ) {
        const auto hit = overhead() ? overhead_context_target() : interaction_target();
        const auto *actor = hit ? fp3d_interaction::context_creature( *hit ) : nullptr;
        talk = actor && actor->as_npc() &&
               realtime::can_speak_to_npc( get_avatar(), *actor->as_npc(), get_map() );
    }
    if( modern_overhead_context() && !live_camera && !talk ) { return {}; }
    bool quick_pickup = false;
    if( !talk && live_camera ) {
        if( !turn_based() || !draw_permitted || construction_preview ) { return {}; }
        // Use the same hit as key-down. Empty storage can be browsed even
        // when the snapshot's generic interaction list omitted the tile.
        const auto target = overhead() ? overhead_context_target() : interaction_target();
        if( !target ) { return {}; }
        quick_pickup = fp3d_interaction::can_browse_on_tap( get_avatar(), get_map(), *target );
        if( !quick_pickup && ( modern_overhead_context() || !interaction_available( target ) ) ) {
            return {};
        }
    } else if( !talk && !interaction_available() ) {
        return {};
    }
    const bool overhead_keys = live_camera && overhead() &&
                               controls() != fp3d_input::mode::first_person_3d;
    const auto &bindings = inp_mngr.get_input_for_action( "FP3D_INTERACT",
                           overhead_keys ? "MODERN_2D" : "FP3D" );
    // 3D gestures resolve raw SDL key codes even when the original menus use
    // character input. get_desc would incorrectly hide those physical bindings.
    const char *verb = quick_pickup ? fp3d_ui::text( "Tap [", "短按[" ) : fp3d_ui::text( "Press [", "按[" );
    return verb + ( bindings.empty() ? std::string( fp3d_ui::text( "Unbound", "未绑定" ) ) :
                    remove_color_tags( bindings.front().long_description() ) ) +
           ( talk ? fp3d_ui::text( "] to talk", "]交谈" ) :
             quick_pickup ? fp3d_ui::text( "] for quick pickup", "]简易拾取" ) :
             overhead_view ? fp3d_ui::text( "] to interact with the target under the cursor", "]与鼠标指向目标互动" ) :
             fp3d_ui::text( "] to interact", "]互动" ) );
}
bool draw_menu_background( int x, int y, int width, int height )
{
    // The inspection cursor and list trails live on the native map. A frozen
    // camera view would cover both the highlighted square and view_offset.
    if( !peer_session && !curtain_peek && controls() == fp3d_input::mode::first_person_3d &&
        ( active_input_category == "LOOK" || active_input_category == "LIST_ITEMS" ||
          active_input_category == "LIST_MONSTERS" ) && !get_creature_tracker().continuous_projection() ) {
        return false;
    }
    SDL_Texture *native_view = gpu_live_world && enabled && in_world ? gpu_live_world->texture() :
                               nullptr;
    if( curtain_peek ) {
        // Keep the previous 3D frame until the peek snapshot completes.
        if( !native_view ) {
            return false;
        }
    } else if( draw_permitted || ( !native_view && !turn_based() ) ) {
        return false;
    }
    if( quick_wheel_input && native_view && !curtain_peek ) {
        // compose() draws the same frozen 3D texture over the whole viewport.
        // Do not put a second copy into the retained terrain buffer.
        return true;
    }
    if( !native_view && !menu_background ) { menu_background = copy_view(); }
    const bool clipped = SDL_RenderClipEnabled( renderer );
    SDL_Rect previous;
    SDL_GetRenderClipRect( renderer, &previous );
    const SDL_Rect destination{ x, y, width, height };
    SDL_SetRenderClipRect( renderer, &destination );
    if( native_view || menu_background ) {
        int output_width = 0, output_height = 0, logical_width = 0, logical_height = 0;
        SDL_GetCurrentRenderOutputSize( renderer, &output_width, &output_height );
        GetLogicalRenderSize( renderer, &logical_width, &logical_height );
        if( logical_width == 0 || logical_height == 0 ) {
            logical_width = output_width;
            logical_height = output_height;
        }
        // Preserve the 3D viewport's aspect and position even when the native
        // terrain window covers only part of it or SDL uses logical scaling.
        const SDL_Rect view{ static_cast<int>( viewport_x * logical_width ),
                             static_cast<int>( viewport_y * logical_height ),
                             static_cast<int>( viewport_width * logical_width ),
                             static_cast<int>( viewport_height * logical_height ) };
        RenderTextureRotatedPixels( renderer, native_view ? native_view : menu_background.get(),
                                    nullptr, &view, 0, nullptr,
                                    native_view ? SDL_FLIP_NONE : SDL_FLIP_VERTICAL );
    } else {
        Uint8 r, g, b, a;
        SDL_GetRenderDrawColor( renderer, &r, &g, &b, &a );
        SDL_SetRenderDrawColor( renderer, 0, 0, 0, 255 );
        RenderFillRectPixels( renderer, &destination );
        SDL_SetRenderDrawColor( renderer, r, g, b, a );
    }
    SDL_SetRenderClipRect( renderer, clipped ? &previous : nullptr );
    // Suppress the terrain draw even if the snapshot could not be copied.
    return true;
}

SDL_Texture_Ptr copy_view()
{
    if( !enabled && modern_2d ) { return copy_2d_display_buffer(); }
    if( gpu_live_world ) {
        auto *source = gpu_live_world->texture();
        float width = 0;
        float height = 0;
        if( !enabled || !source || !SDL_GetTextureSize( source, &width, &height ) ) {
            return {};
        }
        SDL_Texture_Ptr image( SDL_CreateTexture( renderer, SDL_PIXELFORMAT_RGBA32,
                               SDL_TEXTUREACCESS_TARGET, static_cast<int>( width ), static_cast<int>( height ) ) );
        if( !image ) { return {}; }
        auto *previous_target = SDL_GetRenderTarget( renderer );
        if( !SDL_SetRenderTarget( renderer, image.get() ) ) { return {}; }
        // Existing copy_view consumers flip 3D texture snapshots when displaying them.
        const bool copied = SDL_RenderTextureRotated( renderer, source, nullptr, nullptr, 0,
                            nullptr, SDL_FLIP_VERTICAL );
        SDL_SetRenderTarget( renderer, previous_target );
        if( !copied || !SDL_SetTextureBlendMode( image.get(), SDL_BLENDMODE_NONE ) ) {
            return {};
        }
        return image;
    }
    return {};

}

static std::optional<fp3d_targeting::target> interaction_target( const fp3d_camera::pose &display_pose,
        float aspect, float reach, float structure_opacity )
{
    const auto pose = third_person_view ? fp3d_camera::third_person_aim_pose( display_pose,
                      third_camera_anchor( visual_camera( SDL_GetTicks() ) ) ) : display_pose;
    if( overhead_view ) {
        // In the overhead view the pointer is the only target source: a leftover
        // first-person reticle target must never win over the mouse.
        return pointing_target( pose, aspect, reach, structure_opacity );
    }
    // The reticle, prompt and HUD share the same pure snapshot query. Avoid
    // scanning all scene cells again while the camera and snapshot are unchanged.
    static unsigned generation = 0;
    static float previous_yaw = 0;
    static float previous_pitch = 0;
    static fp3d_camera::offset previous_offset;
    static std::optional<fp3d_targeting::target> cached;
    if( generation != latest_scene->render_generation || previous_yaw != pose.yaw ||
        previous_pitch != pose.pitch || previous_offset.x != pose.eye.x ||
        previous_offset.y != pose.eye.y || previous_offset.height != pose.eye.height ) {
        cached = fp3d_targeting::ray( *latest_scene, pose.yaw, pose.pitch, pose.eye, 6.f,
                                      0.f, 0.f, 1.f, false, false, 1.f, true );
        generation = latest_scene->render_generation;
        previous_yaw = pose.yaw;
        previous_pitch = pose.pitch;
        previous_offset = pose.eye;
    }
    return cached;
}

std::optional<fp3d_targeting::target> interaction_target()
{
    const auto frame = targeting_view();
    return frame ? interaction_target( frame->camera, frame->aspect, frame->pointer_reach, frame->structure_opacity ) : std::nullopt;
}

std::optional<tripoint_abs_ms> spell_floor_target( int range )
{
    if( !enabled || !latest_scene || !draw_permitted || range <= 0 ||
        ( overhead_view && !pointer.inside ) ) {
        return std::nullopt;
    }
    const auto frame = targeting_view();
    if( !frame ) {
        return std::nullopt;
    }
    const auto pose = !overhead_view && third_person_view ?
                      fp3d_camera::third_person_aim_pose( frame->camera,
                              third_camera_anchor( visual_camera( SDL_GetTicks() ) ) ) : frame->camera;
    // Use the player's floor as an aiming plane. The chosen storey is applied
    // afterwards, so changing floors doesn't make the cursor jump sideways.
    const auto floor = fp3d_camera::pointer_floor( pose, frame->aspect,
                       overhead_view ? pointer.ndc_x : 0.f, overhead_view ? pointer.ndc_y : 0.f );
    if( floor && ( overhead_view || std::hypot( ( *floor )[0], ( *floor )[1] ) <= range ) ) {
        return latest_scene->origin + tripoint_rel_ms(
                   static_cast<int>( std::lround( ( *floor )[0] ) ),
                   static_cast<int>( std::lround( ( *floor )[1] ) ), 0 );
    }
    if( overhead_view ) {
        return std::nullopt;
    }
    // Above the horizon, aim at maximum range along the camera heading.
    const float a = pose.yaw * 3.14159265358979323846f / 180.f;
    return latest_scene->origin + tripoint_rel_ms( static_cast<int>( range * std::sin( a ) ),
            -static_cast<int>( range * std::cos( a ) ), 0 );
}

std::optional<tripoint_abs_ms> firing_target( int range )
{
    if( !enabled || !latest_scene || range <= 0 ) {
        return std::nullopt;
    }
    const auto frame = targeting_view();
    if( !frame ) {
        return std::nullopt;
    }
    const float distance_limit = std::clamp( static_cast<float>( range ), 1.0f, 64.0f );
    const auto pose = third_person_view ? fp3d_camera::third_person_aim_pose( frame->camera,
                      third_camera_anchor( visual_camera( SDL_GetTicks() ) ) ) : frame->camera;
    // The weapon and the HUD share this exact camera ray. Geometry in front
    // of the crosshair (including sprites and doors) wins over empty space.
    if( const auto hit = fp3d_targeting::ray( *latest_scene, pose.yaw, pose.pitch, pose.eye,
            distance_limit ) ) {
        if( hit->position != latest_scene->origin &&
            ( !modern_throw::preview_range || hit->position.z() == latest_scene->origin.z() ) ) {
            return hit->position;
        }
    }

    // Nothing visible at the reticle: shoot along the camera direction, not
    // at the nearest NPC or the native 2D cursor. Bound the end inside the map.
    constexpr float radians = 3.14159265358979323846f / 180.0f;
    const float sine = std::sin( pose.yaw * radians );
    const float cosine = std::cos( pose.yaw * radians );
    const float cp = std::cos( pose.pitch * radians );
    const float dz = -std::sin( pose.pitch * radians );
    map *here = peer_session ? nullptr : &get_map();
    for( float distance = distance_limit; distance >= 1.0f; distance -= 0.5f ) {
        const tripoint_rel_ms delta(
            static_cast<int>( std::lround( pose.eye.x + distance * sine * cp ) ),
            static_cast<int>( std::lround( pose.eye.y - distance * cosine * cp ) ),
            modern_throw::preview_range ? 0 : static_cast<int>( std::lround( ( pose.eye.height + distance * dz ) /
                                          fp3d_camera::floor_height ) ) );
        const tripoint_abs_ms position = latest_scene->origin + delta;
        if( position != latest_scene->origin &&
            ( here ? here->inbounds( here->get_bub( position ) ) : presented_tile_visible( position ) ) ) {
            return position;
        }
    }
    return std::nullopt;
}

float heading()
{
    if( !enabled ) {
        return 0.0f;
    }
    // The overhead view has no first-person facing; the compass follows the
    // camera azimuth so turning the camera is still legible.
    return overhead_view ? orbit_camera.azimuth : yaw;
}

void set_viewport( int x, int y, int width, int height, int display_width, int display_height )
{
    if( display_width > 0 && display_height > 0 ) {
        const int effective_width = enabled && uses_hud() ? display_width - x : width;
        viewport_x = static_cast<float>( x ) / display_width;
        viewport_y = static_cast<float>( y ) / display_height;
        viewport_width = static_cast<float>( effective_width ) / display_width;
        viewport_height = static_cast<float>( height ) / display_height;
    }
}

void set_input_context( const std::string &input_category )
{
    // The lobby owns the guest loop. Only its live viewport gets camera input.
    static const std::string world_category = "DEFAULTMODE";
    const std::string &category = peer_session && enabled && !peer_modal &&
                                  input_category == "SAVE_BROWSER" ? world_category : input_category;
    active_input_category = category;
    const bool panel_was_open = panel_input;
    realtime_panel_input = category == "REALTIME_PANEL";
    panel_input = category == "FP3D_PANEL" || realtime_panel_input;
    if( panel_input && !panel_was_open ) {
        panel_pointer_at = 0;
        panel_pose_frame_at = 0;
    }
    dialogue_input = category == "DIALOGUE_CHOOSE_RESPONSE";
    world_input = category == "DEFAULTMODE";
    if( !world_input && !( peer_session && !peer_modal ) ) {
        weapon_mode::wheel_open = false;
    }
    construction_input = category == "FP3D_BUILD";
    if( !world_input ) {
        highlight_keys.clear();
        hud_command.reset();
        reset_pointer_room();
        camera_drag.cancel();
    }
    aiming_input = modern_aiming && category == "TARGET";
    if( world_input || category == "MAIN_MENU" ) {
        in_world = world_input;
    }
    context_dropdown = category == "MODERN_2D_CONTEXT" && in_world;
    const bool wheel_was_open = quick_wheel_input;
    quick_wheel_input = category == "FP3D_WHEEL" && !vehicle_status_popup;
    overlay_input = context_dropdown || category == "FP3D_WHEEL" || aiming_input;
    if( category == "MAIN_MENU" ) {
        placement_picker = placement_view = restore_placement_frame = false;
        parked_2d_zoom = DEFAULT_TILESET_ZOOM;
        world_projectiles.clear();
        fp3d_hit_marker::reset();
        turn_redraw_request.satisfied();
        horizons.clear();
        player_motion = {};
        player_face_hp.reset();
        player_face_hurt_at.reset();
        player_dialogue_target.reset();
        player_dialogue_reply.reset();
        player_panel_pose.reset();
        death_camera.reset();
        player_location = {};
        player_melee_facing = {};
        player_air_position.reset();
        player_drag_look.reset();
        fp3d_modern_ui::clear_resume();
        if( gpu_live_world ) {
            gpu_live_world->reset_player_playback();
            gpu_live_world->hide();
        }
        release_world_caches();
    }
    if( !requested() ) {
        return;
    }
    // Native windows are drawn over a frozen 3D background in the terrain
    // draw stage; final composition must not cover their controls.
    const bool was_permitted = draw_permitted;
    draw_permitted = !fp3d_modern_ui::transfer_pending() &&
                     ( category == "DEFAULTMODE" || category == "FP3D_BUILD" || category == "MAIN_MENU" ||
                       category == "FP3D_DEATH_CINEMATIC" || aiming_input || realtime_panel_input );
    if( ( was_permitted || wheel_was_open ) && !draw_permitted ) {
        if( !context_dropdown && !quick_wheel_input ) {
            menu_background = copy_view();
        }
        held_swing.reset();
        swing_pending = false;
        // A native window takes the mouse away: never leave a camera drag open.
        orbit_dragging = false;
        pointer.inside = false;
        secondary_select_pending = false;
        secondary_select_tile.reset();
        dispatched_secondary_tile.reset();
    }
    if( draw_permitted || quick_wheel_input ) { menu_background.reset(); }
    if( ( was_permitted != draw_permitted || wheel_was_open != quick_wheel_input ) && g ) {
        g->invalidate_main_ui_adaptor();
    }
    if( category == "MAIN_MENU" ) {
        fp3d_interaction::cancel_direction_selection();
        fp3d_entry::reset();
        fp3d_inventory::clear_slots();
        latest_scene.reset();
        world_sprite_steps.reset();
        world_creature_steps.reset();
        queued_walk_center.reset();
        latest_2d_hud.reset();
        camera.reset();
        boarded_camera.reset();
        accepted_walk.reset();
        orbit_dragging = false;
        pointer.inside = false;
        secondary_select_pending = false;
        secondary_select_tile.reset();
        dispatched_secondary_tile.reset();
    }
    sync_mouse();
}

void set_peer_session( bool joined, bool blocked )
{
    if( !joined ) {
        fp3d_multiplayer::peer_view::presented = nullptr;
    }
    if( peer_session == joined && peer_modal == blocked ) {
        return;
    }
    peer_secondary_start.reset();
    peer_secondary_short = false;
    const bool leaving = peer_session && !joined;
    if( peer_session != joined ) {
        fp3d_hit_marker::reset();
        world_projectiles.clear();
    }
    if( peer_session != joined || blocked ) {
        modern_reach::reticle = modern_reach::cue::off;
        fp3d_realtime_range::radius = 0;
        fp3d_spell_mode::overlay.reset();
        set_realtime_aim_steadiness( std::nullopt, false );
        weapon_mode::peer_request.clear();
        weapon_mode::wheel_open = false;
    }
    peer_session = joined;
    peer_modal = joined && blocked;
    if( leaving ) {
        fp3d_hud::displayed_work_offer = 0;
        peer_posture = 0;
        peer_scene_turn = 0;
        clear_realtime_player_position();
        set_input_context( "MAIN_MENU" );
    } else if( joined ) {
        set_input_context( "SAVE_BROWSER" );
    }
}

bool peer_world()
{
    return peer_session && view_3d() && gpu_live_world;
}

bool present_peer_scene( const fp3d_multiplayer::peer_view &view,
                         const std::vector<fp3d_multiplayer::peer_pose> &display )
{
    if( !peer_world() || display.empty() || display.front().z != view.terrain.z ) {
        return false;
    }
    static std::uint64_t last_tick = 0;
    static std::uint64_t terrain_revision = 0;
    static std::uint64_t actor_revision = 0;
    static std::vector<std::uint64_t> visible_players;
    static bool cut = false;
    const auto &self = display.front();
    peer_monster_tethers = view.monster_tethers( display, std::chrono::steady_clock::now() );
    using pose = fp3d_multiplayer::peer_pose;
    peer_posture = self.flags;
    std::array<float, 2> direction{};
    if( !( self.flags & fp3d_fling::mask ) && !view.previous.empty() && view.previous.front().id == self.id &&
        view.previous.front().z == self.z ) {
        const float dx = view.players.front().x - view.previous.front().x;
        const float dy = view.players.front().y - view.previous.front().y;
        const float length = std::hypot( dx, dy );
        if( length > .001f && length < 2.f ) {
            direction = { dx / length, dy / length };
        }
    }
    set_realtime_player_position( self.x, self.y, self.z, direction, self.flags & pose::running,
                                  self.flags & ( pose::crouching | pose::prone ) );
    const auto actors = std::chrono::steady_clock::now() - view.creature_time < std::chrono::seconds( 1 ) ?
                        view.creature_tick : 0;
    // A teammate can enter or leave the visible set during interpolation or
    // a same-tick update. Updating offsets alone cannot add or remove sprites.
    const bool same_players = std::equal( display.begin(), display.end(),
                                        visible_players.begin(), visible_players.end(),
    []( const auto &p, std::uint64_t id ) {
        return p.id == id;
    } );
    if( !latest_scene || !same_players || last_tick != view.tick || terrain_revision != view.terrain.version ||
        latest_scene->peer_terrain_serial != view.terrain.received_map_serial ||
        actor_revision != actors || cut != visual_overhead() || latest_scene->origin.z() != self.z ) {
        actor_revision = actors;
        visible_players.clear();
        for( const auto &p : display ) {
            visible_players.push_back( p.id );
        }
        cut = visual_overhead();
        last_tick = view.tick;
        terrain_revision = view.terrain.version;
        set_viewport( 0, 0, 1, 1, 1, 1 );
        // Keep Iris sun angle and moon phase on the same clock as this snapshot's sky.
        peer_scene_turn = view.environment ? view.environment->turn : 0;
        publish( fp3d_multiplayer::capture_peer_scene( view, display, cut,
                 latest_scene ? &*latest_scene : nullptr ) );
    } else {
        bool appearance_changed = false;
        if( fp3d_multiplayer::update_peer_offsets( *latest_scene, view, display, &appearance_changed ) ) {
            latest_scene->render_generation = ++published_generation;
            // A same-tick equipment change can require a new atlas slot.
            // Pure interpolation still reuses the resident materials.
            if( appearance_changed ) {
                contents_generation = latest_scene->render_generation;
            }
        }
    }
    return gpu_live_world->texture() != nullptr;
}

bool host_has_sprite( std::uint64_t entity, const tripoint_abs_ms &position )
{
    return entity && !peer_world() && latest_scene &&
           std::any_of( latest_scene->sprites.begin(), latest_scene->sprites.end(),
    [&]( const fp3d_snapshot::sprite &image ) {
        return image.creature_entity_id == entity && image.position == position;
    } );
}

std::optional<std::pair<int, int>> project_peer( double x, double y, int z, float height )
{
    return peer_world() ? project_world( x, y, z, height ) : std::nullopt;
}

std::optional<std::pair<int, int>> project_world( double x, double y, int z, float height )
{
    const auto &frame = gpu_views.target_view();
    if( !frame || z != frame->origin.z() ) {
        return std::nullopt;
    }
    const auto point = fp3d_camera::project( frame->camera, frame->aspect,
                       x - frame->origin.x() - .5, height, y - frame->origin.y() - .5 );
    if( !point ) {
        return std::nullopt;
    }
    const auto area = viewport_pixels();
    return std::make_pair( area[0] + static_cast<int>( ( 1.f + ( *point )[0] ) * .5f * area[2] ),
                           area[1] + static_cast<int>( ( 1.f - ( *point )[1] ) * .5f * area[3] ) );
}

void publish( fp3d_snapshot::scene_snapshot scene )
{
    fp3d_regression::snapshot_captured( scene.capture_ms );
    fp3d_regression::publish_called();
    if( !latest_scene || latest_scene->origin != scene.origin ||
        latest_scene->visible != scene.visible || latest_scene->remembered != scene.remembered ||
        latest_scene->sprites.size() != scene.sprites.size() ) {
        // A mask-only change cannot alter the terrain histogram.
        const auto count_kinds = [&]() {
            std::array<size_t, 3> counts{};
            using kind = fp3d_snapshot::terrain_kind;
            for( const auto &tile : scene.cells ) {
                counts[0] += tile.kind == kind::wall;
                counts[1] += tile.kind == kind::closed_door;
                counts[2] += tile.kind == kind::open_door;
            }
            return counts;
        };
        static unsigned counted_layout = 0;
        static std::array<size_t, 3> counts{};
        if( !scene.terrain_layout_generation || counted_layout != scene.terrain_layout_generation ) {
            counts = count_kinds();
            counted_layout = scene.terrain_layout_generation;
        }
        DebugLog( D_INFO, D_MAIN ) << "fp3d: snapshot origin=" << scene.origin
                                   << ", visible=" << scene.visible << ", remembered=" << scene.remembered
                                   << ", walls=" << counts[0]
                                   << ", closed_doors=" << counts[1]
                                   << ", open_doors=" << counts[2]
                                   << ", sprites=" << scene.sprites.size()
                                   << ", landscape_patches=" << scene.landscape.size()
                                   << ", z_range=" << scene.min_z << ".." << scene.max_z
                                   << ", capture_ms=" << scene.capture_ms;
    }
    // capture() already connected these stairs; avoid a second full-scene
    // scan and sort when publishing each turn. Synthetic scenes still work.
    if( !scene.stairs_connected ) {
        fp3d_snapshot::connect_stairs( scene );
    }
    const unsigned now = SDL_GetTicks();
    // One continuous world-space trajectory for all three live 3D cameras.
    camera.confirm( scene.origin, now, accepted_walk && *accepted_walk == scene.origin, true );
    if( motion_tick && !peer_session && scene.camera_geometry && !player_motion.death ) {
        local_motion.capture( scene, *motion_tick );
        local_motion.apply( scene, *motion_tick, motion_fraction );
    } else if( motion_tick ) {
        local_motion = {};
    }
    confirm_display_seat( scene, now );
    scene.render_generation = ++published_generation;
    light_inputs_generation = scene.render_generation;
    contents_generation = scene.render_generation;
    if( !scene.geometry_generation ) {
        fp3d_snapshot::reuse_geometry( scene, latest_scene ? &*latest_scene : nullptr );
    }
    auto &index = live_terrain_index();
    index.invalidate_vehicle_roofs();
    if( gpu_live_world && in_world && get_option<bool>( "FP3D_EXPERIMENTAL_TERRAIN_THREAD" ) ) {
        index.stage_background( scene );
    } else {
        index.cancel_background();
    }
    latest_scene = std::move( scene );
}

bool gpu_world_qa_requested()
{
    const char *path = std::getenv( "CDDA_FP3D_GPU_WORLD_QA_PATH" );
    return gpu_2d_available && !gpu_live_world && !gpu_world_qa_attempted && path && *path;
}

static std::optional<fp3d_targeting::edge_outline> pointer_sprite_outline(
    const fp3d_snapshot::scene_snapshot &scene, const fp3d_targeting::target &target,
    const fp3d_camera::pose &pose, float aspect )
{
    using fp3d_snapshot::sprite_kind;
    const auto sprite = std::find_if( scene.sprites.begin(), scene.sprites.end(),
    [&]( const fp3d_snapshot::sprite & image ) {
        return !image.is_avatar && image.position == target.position && image.id == target.id &&
               ( target.creature_entity_id ? image.creature_entity_id == target.creature_entity_id :
                 !target.creature_offset || image.realtime_offset == target.creature_offset ) &&
               ( target.type == fp3d_targeting::kind::item ? image.kind == sprite_kind::item :
                 image.kind == sprite_kind::character || image.kind == sprite_kind::monster );
    } );
    if( sprite == scene.sprites.end() ) {
        return std::nullopt;
    }
    const auto p = sprite->position - scene.origin;
    const auto motion = sprite->realtime_offset.value_or( std::array<float, 2>{} );
    const auto wave = fp3d_item_float::sample( *sprite, fp3d_item_float::clock_ms() );
    const std::array<float, 3> base{ p.x() + motion[0] + wave.x,
                                    p.z() * fp3d_camera::floor_height + sprite->elevation + wave.lift,
                                    p.y() + motion[1] + wave.y };
    const fp3d_camera::frustum camera( pose.yaw, pose.pitch, aspect );
    const std::array<float, 3> right{ camera.right_x(), 0.f, camera.right_z() };
    const std::array<float, 3> up{ camera.up_x(), camera.up_y(), camera.up_z() };
    fp3d_materials::sprite_quad quad;
    const auto *alpha = fp3d_materials::sprite_alpha( *sprite, SDL_GetTicks(), &quad );
    using fp3d_geometry::billboard_position;
    fp3d_targeting::edge_outline outline{ { billboard_position( base, right, up, quad.left, quad.bottom ),
            billboard_position( base, right, up, quad.right, quad.bottom ),
            billboard_position( base, right, up, quad.right, quad.top ),
            billboard_position( base, right, up, quad.left, quad.top ) } };
    if( alpha ) {
        const auto vertex = [&]( float x, float y ) {
            float u = x / alpha->width;
            if( sprite->mirrored && !quad.symbol ) { u = 1.f - u; }
            return billboard_position( base, right, up, quad.left + u * ( quad.right - quad.left ),
                                       quad.top - y / alpha->height * ( quad.top - quad.bottom ) );
        };
        alpha->edges( 0, 0, alpha->width, alpha->height, [&]( int x1, int y1, int x2, int y2 ) {
            outline.segments.push_back( { vertex( x1, y1 ), vertex( x2, y2 ) } );
        } );
    }
    return outline;
}

void draw_context_highlights()
{
    struct marker {
        tripoint_abs_ms position;
        std::string name;
        SDL_Color color;
        int text_color;
        std::optional<fp3d_targeting::edge_outline> outline;
    };
    static std::vector<marker> markers;
    static uint64_t next_scan = 0;
    static tripoint_abs_ms last_origin;
    static bool last_overhead = false;
    if( highlight_keys.empty() || !world_pointer_input() || !modern_overhead_context() ||
        !draw_permitted || !g || construction_preview ) {
        next_scan = 0;
        return;
    }
    const auto frame = overhead() ? targeting_view() : std::nullopt;
    if( overhead() ? !frame || !latest_scene : !tilecontext || !use_tiles ) {
        return;
    }
    const avatar &you = get_avatar();
    const map &here = get_map();
    const uint64_t now = SDL_GetTicks();
    const auto origin = you.pos_abs();
    if( now >= next_scan || last_origin != origin || last_overhead != overhead() ) {
        markers.clear();
        next_scan = now + 180;
        last_origin = origin;
        last_overhead = overhead();
        const auto missions = you.get_active_missions();
        for( const auto &p : closest_points_first( you.pos_bub( here ), 8 ) ) {
            if( markers.size() == 20 ) { break; }
            if( !here.inbounds( p ) || !you.sees( here, p ) ) { continue; }
            const auto target = fp3d_interaction::tile_target( p, you, here );
            if( !target ) { continue; }
            using fp3d_targeting::kind;
            marker result{ target->position, {}, { 239, 178, 59, 245 }, 11, std::nullopt };
            const Creature *creature = fp3d_interaction::context_creature( *target );
            const monster *mon = creature ? creature->as_monster() : nullptr;
            const auto task = std::find_if( missions.begin(), missions.end(), [&]( const mission *active ) {
                return active && ( ( mon && mon->mission_ids.count( active->get_id() ) ) ||
                                   ( active->has_target() &&
                                     coords::project_to<coords::ms>( active->get_target() ) +
                                     point_rel_ms( SEEX, SEEY ) == target->position ) );
            } );
            if( task != missions.end() ) {
                result.name = ( *task )->name();
                result.color = { 190, 112, 255, 245 };
                result.text_color = 13;
            } else if( creature ) {
                const auto attitude = creature->attitude_to( you );
                if( attitude == Creature::Attitude::HOSTILE ) {
                    result.color = { 246, 83, 79, 245 };
                    result.text_color = 12;
                } else if( creature->as_npc() && attitude == Creature::Attitude::FRIENDLY ) {
                    result.color = { 95, 177, 255, 245 };
                    result.text_color = 9;
                } else {
                    continue;
                }
                result.name = creature->disp_name();
            } else if( target->type == kind::item && here.accessible_items( p ) ) {
                result.name = here.maptile_at( p ).get_uppermost_item().tname();
                result.color = { 112, 216, 125, 245 };
                result.text_color = 10;
            } else {
                const auto choices = fp3d_interaction::context_2d_entries( p, you, here, &*target );
                if( !fp3d_interaction::default_context_entry( choices ) ) { continue; }
                if( const auto part = here.veh_at( p ) ) {
                    result.name = part->vehicle().name;
                } else {
                    result.name = here.has_furn( p ) ? here.furn( p )->name() : here.tername( p );
                }
            }

            if( frame && ( creature || target->type == kind::item ) ) {
                auto sprite_target = *target;
                const auto image = std::find_if( latest_scene->sprites.begin(), latest_scene->sprites.end(),
                [&]( const auto &value ) {
                    return value.position == target->position && !value.is_avatar &&
                           ( creature ? value.kind == fp3d_snapshot::sprite_kind::monster ||
                             value.kind == fp3d_snapshot::sprite_kind::character :
                             value.kind == fp3d_snapshot::sprite_kind::item );
                } );
                if( image == latest_scene->sprites.end() ) { continue; }
                sprite_target.id = image->id;
                result.outline = pointer_sprite_outline( *latest_scene, sprite_target, frame->camera, frame->aspect );
            } else if( frame && target->type == kind::furniture ) {
                const auto cell = std::find_if( latest_scene->cells.begin(), latest_scene->cells.end(),
                [&]( const auto &tile ) { return tile.position == target->position; } );
                if( cell != latest_scene->cells.end() && cell->furniture ) {
                    const auto delta = target->position - origin;
                    float radius = .1f;
                    float height = .1f;
                    for( const auto &part : fp3d_models::object_parts( cell->furniture->shape,
                            cell->furniture->id ) ) {
                        radius = std::max( { radius, std::abs( part.x ) + part.width / 2,
                                             std::abs( part.z ) + part.depth / 2 } );
                        height = std::max( height, part.top );
                    }
                    const float x = delta.x();
                    const float z = delta.y();
                    result.outline = fp3d_targeting::edge_outline{ {{
                            { x - radius, 0, z - radius }, { x + radius, 0, z - radius },
                            { x + radius, 0, z + radius }, { x - radius, 0, z + radius }
                        }}, height };
                }
            }
            markers.push_back( std::move( result ) );
        }
    }
    if( markers.empty() ) { return; }

    int width = 0, height = 0;
    GetLogicalRenderSize( renderer, &width, &height );
    if( width <= 0 || height <= 0 ) { SDL_GetCurrentRenderOutputSize( renderer, &width, &height ); }
    const SDL_Rect clip{ static_cast<int>( viewport_x * width ), static_cast<int>( viewport_y * height ),
                         static_cast<int>( viewport_width * width ), static_cast<int>( viewport_height * height ) };
    if( clip.w <= 0 || clip.h <= 0 ) { return; }
    SDL_Rect previous_clip;
    const bool clipped = SDL_RenderClipEnabled( renderer );
    SDL_GetRenderClipRect( renderer, &previous_clip );
    SDL_SetRenderClipRect( renderer, &clip );
    SDL_Color previous_color;
    SDL_GetRenderDrawColor( renderer, &previous_color.r, &previous_color.g, &previous_color.b, &previous_color.a );
    std::vector<SDL_Rect> labels;
    labels.reserve( markers.size() );
    const auto project = [&]( const std::array<float, 3> &v ) -> std::optional<SDL_FPoint> {
        const auto screen = fp3d_camera::project( frame->camera, frame->aspect, v[0], v[1], v[2] );
        if( !screen ) { return std::nullopt; }
        return SDL_FPoint{ clip.x + ( ( *screen )[0] + 1.f ) * .5f * clip.w,
                           clip.y + ( 1.f - ( *screen )[1] ) * .5f * clip.h };
    };
    for( const auto &mark : markers ) {
        SDL_SetRenderDrawColor( renderer, mark.color.r, mark.color.g, mark.color.b, mark.color.a );
        point label;
        if( frame ) {
            const auto delta = mark.position - frame->origin;
            const float x = delta.x(), z = delta.y();
            const auto anchor = project( { x, mark.outline ? std::max( .9f, mark.outline->height ) : .3f, z } );
            if( !anchor ) { continue; }
            label = point( anchor->x, anchor->y );
            const auto edge = [&]( const auto &from, const auto &to ) {
                const auto a = project( from );
                const auto b = project( to );
                if( a && b ) { SDL_RenderLine( renderer, a->x, a->y, b->x, b->y ); }
            };
            if( mark.outline && !mark.outline->segments.empty() ) {
                for( const auto &segment : mark.outline->segments ) { edge( segment[0], segment[1] ); }
            } else {
                const std::array<std::array<float, 3>, 4> ground = {{
                        { x - .43f, .04f, z - .43f }, { x + .43f, .04f, z - .43f },
                        { x + .43f, .04f, z + .43f }, { x - .43f, .04f, z + .43f }
                    }};
                auto corners = mark.outline ? mark.outline->corners : ground;
                if( mark.outline ) {
                    for( auto &corner : corners ) { corner[1] += mark.outline->height; }
                }
                for( size_t i = 0; i < corners.size(); ++i ) {
                    edge( corners[i], corners[( i + 1 ) % corners.size()] );
                    if( mark.outline && mark.outline->height > 0 ) {
                        edge( corners[i], mark.outline->corners[i] );
                    }
                }
            }
        } else {
            const point screen = tilecontext->player_to_screen( here.get_bub( mark.position ).xy() );
            const int w = tilecontext->get_tile_width();
            const int h = tilecontext->get_tile_height();
            if( tilecontext->is_isometric() ) {
                const float x = screen.x + w / 2.f;
                const float y = screen.y + h - w / 4.f;
                const SDL_FPoint diamond[] = { { x, y - w / 4.f }, { x + w / 2.f, y },
                    { x, y + w / 4.f }, { x - w / 2.f, y }, { x, y - w / 4.f }
                };
                SDL_RenderLines( renderer, diamond, 5 );
            } else {
                const SDL_Rect tile{ screen.x, screen.y, w, h };
                RenderRectPixels( renderer, &tile );
            }
            label = screen + point( w / 2, 0 );
        }
        const std::string name = utf8_truncate( remove_color_tags( mark.name ), 22 );
        const int w = utf8_width( name ) * fontwidth + 6;
        for( int shift = 0; shift <= 2; ++shift ) {
            const int y = label.y - shift * ( fontheight + 3 );
            const SDL_Rect box{ label.x - w / 2, y - fontheight - 1, w, fontheight + 2 };
            if( box.x < clip.x || box.y < clip.y ||
                box.x + box.w > clip.x + clip.w || box.y + box.h > clip.y + clip.h ||
                std::any_of( labels.begin(), labels.end(), [&]( const auto &other ) {
                    return SDL_HasRectIntersection( &other, &box );
                } ) ) { continue; }
            SDL_SetRenderDrawColor( renderer, 12, 13, 15, 225 );
            RenderFillRectPixels( renderer, &box );
            draw_fp3d_overlay_text( name, point( label.x, y ), mark.text_color );
            labels.push_back( box );
            break;
        }
    }
    SDL_SetRenderDrawColor( renderer, previous_color.r, previous_color.g, previous_color.b, previous_color.a );
    SDL_SetRenderClipRect( renderer, clipped ? &previous_clip : nullptr );
}

static float held_item_strike( unsigned now )
{
    if( swing_pending ) {
        held_swing.start( now );
        swing_pending = false;
    }
    return std::clamp( held_swing.amount( now ), 0.f, 1.f );
}

static std::optional<float> player_heading_to( const tripoint_abs_ms &target )
{
    const auto delta = target - get_avatar().pos_abs();
    if( delta.x() == 0 && delta.y() == 0 ) {
        return std::nullopt;
    }
    constexpr float degrees = 180.f / 3.14159265359f;
    return std::atan2( static_cast<float>( delta.x() ), -static_cast<float>( delta.y() ) ) * degrees;
}

static std::optional<activity_pose> survival_activity( const player_activity &act )
{
    using action = fp3d_player_model::activity_action;
    const std::string_view id = act.id().str();
    const auto location = []( const item_location &item ) -> std::optional<tripoint_abs_ms> {
        return item ? std::optional<tripoint_abs_ms>( item.pos_abs() ) : std::nullopt;
    };
    if( id == "ACT_CRAFT" || id == "ACT_DISASSEMBLE" || id == "ACT_REPAIR_ITEM" ||
        id == "ACT_MEND_ITEM" ) {
        const item_location *target = act.targets.empty() ? nullptr : &act.targets.back();
        if( const auto *disassembly = dynamic_cast<const disassemble_activity_actor *>( act.get_actor() ) ) {
            target = &disassembly->target;
        }
        const bool ground_repair = ( id == "ACT_REPAIR_ITEM" || id == "ACT_MEND_ITEM" ) &&
                                   target && *target && target->where() == item_location::type::map;
        return activity_pose{ ground_repair ? action::kneeling_work : action::standing_work,
                              target ? location( *target ) : std::nullopt };
    }
    if( const auto *butchery = dynamic_cast<const butchery_activity_actor *>( act.get_actor() ) ) {
        if( const item_location *corpse = butchery->current_corpse(); corpse && *corpse ) {
            return activity_pose{ action::kneeling_work, location( *corpse ) };
        }
    }
    if( const auto *harvest = dynamic_cast<const harvest_activity_actor *>( act.get_actor() ) ) {
        return activity_pose{ action::harvest, get_map().get_abs( harvest->harvest_target() ) };
    }
    auto target = act.placement == tripoint_abs_ms::min ||
                  act.placement == player_activity::invalid_place ?
                  std::nullopt : std::optional<tripoint_abs_ms>( act.placement );
    bool low_vehicle_part = false;
    if( id == "ACT_VEHICLE" && act.values.size() >= 7 ) {
        const map &here = get_map();
        target = tripoint_abs_ms( act.values[0], act.values[1], get_avatar().posz() );
        if( const auto at = here.veh_at( here.get_bub( *target ) ) ) {
            const vehicle &veh = at->vehicle();
            const int part = act.values[6];
            low_vehicle_part = part >= 0 && part < veh.part_count() &&
                               veh.part( part ).info().has_flag( VPFLAG_WHEEL );
        }
    }
    if( const auto daily = fp3d_player_model::daily_activity( id, low_vehicle_part ) ) {
        if( const auto *lock = dynamic_cast<const lockpick_activity_actor *>( act.get_actor() ) ) {
            target = lock->work_target();
        } else if( const auto *pry = dynamic_cast<const prying_activity_actor *>( act.get_actor() ) ) {
            target = get_map().get_abs( pry->work_target() );
        } else if( const auto *aid = dynamic_cast<const firstaid_activity_actor *>( act.get_actor() ) ) {
            const auto *patient = aid->patient_id() != get_avatar().getID() ?
                                  g->find_npc( aid->patient_id() ) : nullptr;
            target = patient ? std::optional<tripoint_abs_ms>( patient->pos_abs() ) : std::nullopt;
        }
        return activity_pose{ *daily, target };
    }
    if( id == "ACT_BUILD" ) {
        return activity_pose{ action::build, target };
    }
    if( id == "ACT_CHOP_TREE" || id == "ACT_CHOP_LOGS" ) {
        return activity_pose{ action::chop_tree, target };
    }
    if( id == "ACT_PLANT_SEED" ) {
        return activity_pose{ action::plant, target };
    }
    if( id == "ACT_HARVEST" || id == "ACT_FORAGE" ) {
        return activity_pose{ action::harvest, target };
    }
    return std::nullopt;
}

static std::optional<fp3d_player_model::activity_action> workout_animation( const player_activity &act )
{
    using action = fp3d_player_model::activity_action;
    const auto *workout = dynamic_cast<const workout_activity_actor *>( act.get_actor() );
    if( !workout || workout->catching_breath() ) {
        return std::nullopt;
    }
    const std::string_view id = act.id().str();
    if( id == "ACT_WORKOUT_LIGHT" ) {
        return action::light_exercise;
    }
    if( id == "ACT_WORKOUT_MODERATE" ) {
        return action::moderate_exercise;
    }
    if( id == "ACT_WORKOUT_ACTIVE" ) {
        return action::active_exercise;
    }
    if( id == "ACT_WORKOUT_HARD" ) {
        return action::hard_exercise;
    }
    return std::nullopt;
}

static bool framegen_requested()
{
    static const bool qa_enabled = env_enabled( "CDDA_FP3D_EXPERIMENTAL_FRAMEGEN" );
    return qa_enabled || get_option<bool>( "FP3D_FRAMEGEN" );
}

static bool iris_allows_temporal()
{
    if( fp3d_shaderpacks::selected() == "off" ) {
        return true;
    }
    const auto selected = fp3d_shaderpacks::selected_iris_pack();
    return gpu_live_world && gpu_live_world->supports_iris_temporal( selected.revision );
}

static bool framegen_qa()
{
    return env_enabled( "CDDA_FP3D_FRAMEGEN_QA" );
}

static bool framegen_view_eligible()
{
    return gpu_live_world && window && in_world && world_input && draw_permitted &&
           !panel_input && !aiming_input && !curtain_peek && !death_camera &&
           !preloading_iris && !context_dropdown && !camera_transition.active( SDL_GetTicks() ) &&
           ( framegen_qa() || ( SDL_GetWindowFlags( window ) & SDL_WINDOW_INPUT_FOCUS ) );
}

static unsigned framegen_interval()
{
    if( !framegen_view_eligible() || !framegen_requested() || !iris_allows_temporal() ) {
        return 0;
    }
    const auto *mode = SDL_GetCurrentDisplayMode( SDL_GetDisplayForWindow( window ) );
    if( !mode || !std::isfinite( mode->refresh_rate ) || mode->refresh_rate < 90.f ) {
        return framegen_qa() ? 8 : 0;
    }
    return std::max( 4u, static_cast<unsigned>( 1000.f / mode->refresh_rate ) );
}

static void prepare_world_projectiles( fp3d_gpu_world_qa::prepared_world &world,
                                       const tripoint_abs_ms &origin )
{
    const auto links = peer_session ? peer_monster_tethers :
                       g && in_world && get_creature_tracker().continuous_projection() ?
                       realtime::seen_monster_tethers( get_avatar(), reality_bubble() ) :
                       std::vector<realtime::monster_tether_line>{};
    if( world_projectiles.empty() && links.empty() ) {
        return;
    }
    const auto now = SDL_GetTicks();
    world.projectiles.inverse_extent = { 1.f / world.width, 1.f / world.height, 0.f, 0.f };
    for( auto it = world_projectiles.begin(); it != world_projectiles.end(); ) {
        if( !it->animation_start ) {
            it->animation_start = now;
        }
        const auto elapsed = now - *it->animation_start;
        if( elapsed >= fp3d_projectile_fx::duration( it->type, it->path.size() - 1, world.overhead,
                      it->realtime ) ) {
            it = world_projectiles.erase( it );
            continue;
        }
        std::vector<fp3d_projectile_fx::position> points;
        points.reserve( it->path.size() );
        for( const auto &location : it->path ) {
            const auto d = location - origin;
            points.push_back( { static_cast<float>( d.x() ), d.z() * fp3d_camera::floor_height + 1.05f,
                                static_cast<float>( d.y() ) } );
        }
        points.front()[0] += it->offsets.start[0];
        points.front()[2] += it->offsets.start[1];
        points.back()[0] += it->offsets.end[0];
        points.back()[2] += it->offsets.end[1];
        const auto d = it->path[1] - it->path[0];
        const auto span = std::hypot( static_cast<float>( d.x() ), static_cast<float>( d.y() ) );
        // Start just to the right of the player's eye line so point-blank
        // shots are visible instead of collapsing into the crosshair.
        if( !world.overhead && it->type == fp3d_projectile_fx::kind::thrown ) {
            const float distance = std::hypot( points.back()[0] - points.front()[0],
                                              points.back()[2] - points.front()[2] );
            for( size_t n = 0; n < points.size(); ++n ) {
                const float t = n / static_cast<float>( points.size() - 1 );
                points[n][1] += modern_throw::height( distance, t ) - 1.05f;
            }
        } else if( !world.overhead && it->type != fp3d_projectile_fx::kind::npc_bullet ) {
            if( span > 0.f ) {
                points.front()[0] -= ( d.y() * .16f - d.x() * .21f ) / span;
                points.front()[2] += ( d.x() * .16f + d.y() * .21f ) / span;
            }
            points.front()[1] += .17f;
        }
        if( const auto visual = fp3d_projectile_fx::sample( points, world.camera, it->type, elapsed,
                                world.overhead, it->realtime ) ) {
            world.projectiles.segments[world.projectile_count++] = *visual;
        }
        ++it;
    }
    for( const auto &link : links ) {
        if( world.projectile_count >= fp3d_projectile_fx::limit ) {
            break;
        }
        const auto x = [&]( double value ) { return static_cast<float>( value - origin.x() - .5 ); };
        const auto y = [&]( double value ) { return static_cast<float>( value - origin.y() - .5 ); };
        const float height = ( link.z - origin.z() ) * fp3d_camera::floor_height + 1.10f;
        auto tail = world.camera.transform( x( link.from_x ), height, y( link.from_y ) );
        auto head = world.camera.transform( x( link.to_x ), height - .20f, y( link.to_y ) );
        constexpr float minimum_w = .08f;
        if( head[3] < minimum_w && tail[3] < minimum_w ) {
            continue;
        }
        if( head[3] < minimum_w || tail[3] < minimum_w ) {
            auto &near = head[3] < minimum_w ? head : tail;
            const auto &far = head[3] < minimum_w ? tail : head;
            const float t = ( minimum_w - near[3] ) / ( far[3] - near[3] );
            for( unsigned i = 0; i < near.size(); ++i ) {
                near[i] += ( far[i] - near[i] ) * t;
            }
        }
        const auto color = link.tongue ? fp3d_projectile_fx::point4{ .9f, .34f, .57f, 1.f } :
                           fp3d_projectile_fx::point4{ .60f, .26f, .37f, 1.f };
        // The projection is clipped at the camera and depth-tested by the
        // existing world-line pass; unlike gun tracers it spans both anchors.
        world.projectiles.segments[world.projectile_count++] =
            fp3d_projectile_fx::segment{ head, tail, color, { 4.2f, 4.f, .94f, 0.f } };
    }
}

static void prepare_gpu_world( const fp3d_snapshot::scene_snapshot &scene,
                               fp3d_camera::pose view, bool overhead, bool reuse_material_slots = false,
                               std::optional<unsigned> frame_tick = std::nullopt )
{
    static const bool frustum_qa = env_enabled( "CDDA_FP3D_PLAYER_FRUSTUM_QA" );
    if( frustum_qa && overhead && gpu_live_world && fp3d_regression::iris_feature_qa_directory() ) {
        static Uint64 ready = 0;
        static bool previous = false;
        const auto tick = SDL_GetTicks();
        if( !ready && gpu_live_world->player_frame_stamp().poses >= 8 ) {
            ready = tick;
        }
        const bool look_away = ready && tick - ready >= 800 && tick - ready < 2100;
        if( look_away != previous ) {
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: player camera QA look_away=%d", look_away );
            previous = look_away;
        }
        if( look_away ) {
            view.yaw += 180.f;
            view.pitch = -view.pitch;
        }
    }
    Uint32 width = 512;
    Uint32 height = 512;
    if( gpu_live_world || gpu_world_composite_path() ) {
        auto area = viewport_pixels();
        if( area[2] <= 0 || area[3] <= 0 ) {
            SDL_GetRenderOutputSize( renderer, &area[2], &area[3] );
        }
        if( area[2] > 0 && area[3] > 0 ) {
            const float longest_edge = std::max( area[2], area[3] );
            const float scale = gpu_live_world ? std::min( 1.f, 4096.f / longest_edge ) :
                                512.f / longest_edge;
            width = std::max( 1l, std::lround( area[2] * scale ) );
            height = std::max( 1l, std::lround( area[3] * scale ) );
        }
    }
    // Unknown packs keep their own temporal passes and original render size.
    const fp3d_upscale::dimensions display_extent{ width, height };
    const auto upscale = width >= 256 && height >= 192 && gpu_live_world && draw_permitted &&
                         !curtain_peek && !panel_input && !preloading_iris &&
                         iris_allows_temporal() ?
                         gpu_live_world->experimental_upscaler( get_option<std::string>( "FP3D_UPSCALE" ) ) :
                         fp3d_upscale::method::off;
    if( upscale != fp3d_upscale::method::off ) {
        const auto input_extent = fp3d_upscale::quality_resolution( display_extent );
        width = input_extent.width;
        height = input_extent.height;
    }
    const float aspect = static_cast<float>( width ) / height;
    const bool framegen = width >= 170 && height >= 128 && framegen_interval() &&
                          gpu_live_world->framegen_available();
    const bool clean_fixture = fp3d_regression::vehicle_fixture_ready() &&
                               ( std::getenv( "CDDA_FP3D_VEHICLE_QA_CARTS" ) ||
                                 std::getenv( "CDDA_FP3D_VEHICLE_QA_CABINS" ) );
    const auto aim = gpu_live_world && !peer_session && !player_motion.death && !aiming_input && !clean_fixture ?
                     interaction_target( view, aspect, overhead_pointer_reach(),
                                         overhead ? fp3d_camera::open_structure_opacity( orbit_camera.distance ) : 1.f ) : std::nullopt;
    const bool selecting_with_pointer = overhead && fp3d_interaction::direction_selection_pending();
    std::optional<fp3d_targeting::edge_outline> outline;
    if( aim && ( !selecting_with_pointer ||
                 ( world_input && g && fp3d_interaction::direction_selection_accepts(
                       *aim, get_avatar(), get_map() ) ) ) ) {
        outline = aim->outline;
        const bool hover_monster = overhead && world_pointer_input() && !selecting_with_pointer &&
                                   visible_pointer_monster( *aim );
        const bool hover_item = overhead && world_pointer_input() &&
                                aim->type == fp3d_targeting::kind::item;
        if( ( selecting_with_pointer || hover_monster || hover_item ) && !outline &&
            ( aim->type == fp3d_targeting::kind::item || aim->type == fp3d_targeting::kind::creature ) ) {
            outline = pointer_sprite_outline( scene, *aim, view, aspect );
        }
        if( outline && hover_monster && fp3d_interaction::can_quick_melee( get_avatar(), get_map(),
                get_map().get_bub( aim->position ) ) ) {
            outline->color = { 1.f, .12f, .12f, 1.f };
        }
    }
    if( !overhead && modern_reach::reticle == modern_reach::cue::ready && !player_motion.death ) {
        const auto picked = interaction_target( view, aspect, 6.f, 1.f );
        if( picked && picked->type == fp3d_targeting::kind::creature ) {
            outline = pointer_sprite_outline( scene, *picked, view, aspect );
            if( outline ) {
                outline->color = { .4f, 1.f, .68f, 1.f };
            }
        }
    }
    const auto *iris = gpu_live_world ? &fp3d_shaderpacks::poll_iris_compilation() : nullptr;
    const bool iris_ready = iris && !iris->running && iris->diagnostics.empty() && !iris->stages.empty();
    const bool clear_glass = iris && fp3d_shaderpacks::selected() != "off";
    static const efftype_id downed( "downed" );
    player_motion.crouching = peer_session ? scene.player_crouching :
                              g && ( get_avatar().is_crouching() ||
                                     ( get_creature_tracker().continuous_projection() &&
                                       get_avatar().has_effect( downed ) ) );
    const bool third_body = frame_tick && !overhead && ( death_camera || third_person_view ||
                            ( transition_third && camera_transition.active( *frame_tick ) ) );
    const auto body_eye = third_body ? visual_camera( *frame_tick ) : fp3d_camera::offset{};
    const float eye_distance = std::hypot( view.eye.x - body_eye.x, view.eye.y - body_eye.y,
                                            view.eye.height - body_eye.height );
    const bool external_avatar = third_body &&
                                 ( !death_camera || std::hypot( view.eye.x, view.eye.y ) >= .8f );
    const bool close_fade = external_avatar && !death_camera &&
                            get_option<bool>( "FP3D_THIRD_PERSON_AVATAR_FADE" );
    const float near_opacity = close_fade ? fp3d_camera::close_avatar_opacity( eye_distance ) : 1.f;
    const float avatar_opacity = external_avatar && !death_camera && !third_person_view ?
                                 near_opacity * std::clamp( eye_distance / .25f, 0.f, 1.f ) : near_opacity;
    fp3d_player_model::face_view face;
    face.auto_blink = get_option<bool>( "FP3D_PLAYER_VRM_BLINK" );
    face.eye_tracking = get_option<bool>( "FP3D_PLAYER_VRM_GAZE" );
    bool trying_to_sleep = false;
    if( peer_session ) {
        face.sleeping = peer_posture & fp3d_multiplayer::peer_pose::sleeping;
    } else if( g ) {
        static const efftype_id sleep( "sleep" );
        face.sleeping = get_avatar().has_effect( sleep );
        trying_to_sleep = get_avatar().in_sleep_state() && !face.sleeping;
        const auto hp = get_avatar().get_hp();
        const auto now = SDL_GetTicks();
        if( player_face_hp && hp < *player_face_hp ) {
            player_face_hurt_at = now;
            if( !player_motion.activities.one_shot ) {
                player_activity_started( fp3d_player_model::activity_action::hit );
            }
        }
        player_face_hp = hp;
        if( player_face_hurt_at ) {
            face.hurt = std::max( 0.f, 1.f - ( now - *player_face_hurt_at ) / 550.f );
        }
    }
    const bool camera_aim = aiming_input || realtime_weapon_raised || realtime_aim_steadiness;
    const bool follow_view = !overhead && ( !third_person_view || third_camera_locked || camera_aim );
    if( overhead && right_camera_dragging() && player_drag_look ) {
        face.target = fp3d_vrm::vec3{ ( *player_drag_look )[0], fp3d_camera::eye_height * .65f,
                                    ( *player_drag_look )[1] };
    } else if( aim && !peer_session && g && overhead ) {
        const auto delta = aim->position - get_avatar().pos_abs();
        if( delta.x() != 0 || delta.y() != 0 || delta.z() != 0 ) {
            face.target = fp3d_vrm::vec3{ static_cast<float>( delta.x() ),
                                        delta.z() * fp3d_camera::floor_height + fp3d_camera::eye_height * .65f,
                                        static_cast<float>( delta.y() ) };
        }
    } else if( follow_view ) {
        constexpr float radians = 3.14159265359f / 180.f;
        constexpr float distance = 12.f;
        const float heading = view.yaw * radians;
        const float elevation = view.pitch * radians;
        const float horizontal = distance * std::cos( elevation );
        face.target = fp3d_vrm::vec3{ horizontal * std::sin( heading ),
                                    fp3d_camera::eye_height - distance * std::sin( elevation ),
                                    -horizontal * std::cos( heading ) };
    }
    fp3d_player_model::secondary_view secondary;
    secondary.springs_enabled = get_option<bool>( "FP3D_PLAYER_VRM_SPRINGS" );
    secondary.physics_quality = get_option<int>( "FP3D_PLAYER_PHYSICS_QUALITY" );
    if( peer_session || g ) {
        const auto tile = peer_session ? scene.origin : get_avatar().pos_abs();
        secondary.tile = { tile.x(), tile.y(), tile.z() };
    }
    const unsigned now = frame_tick.value_or( SDL_GetTicks() );
    const bool walk_sprites = frame_tick && in_world && get_option<bool>( fp3d_sprite_walk::option );
    const bool animate_creatures = frame_tick && in_world && get_option<bool>( "FP3D_CREATURE_ANIMATION" );
    if( !animate_creatures ) {
        world_creature_steps.reset();
    }
    if( !walk_sprites ) {
        world_sprite_steps.reset();
    }
    auto placement = player_location.update( secondary.tile, now );
    // Every live view samples the same confirmed world-space trajectory. Keep
    // the player's position continuous while only the camera changes modes.
    fp3d_camera::offset avatar_offset{};
    if( scene.rider && scene.rider->continuous ) {
        // Use the same anchor for sprites, VRM and MMD, including passengers
        // walking between seats or sleeping in a moving cabin.
        avatar_offset.x = scene.player_offset[0];
        avatar_offset.y = scene.player_offset[1];
        placement.offset[0] = avatar_offset.x;
        placement.offset[2] = avatar_offset.y;
    } else if( frame_tick && !scene.rider ) {
        avatar_offset = realtime_player_position ? visual_camera( now ) :
                        camera.relative_to( scene.origin, now );
        placement.offset[0] = avatar_offset.x;
        placement.offset[2] = avatar_offset.y;
    }
    if( follow_view ) {
        placement.heading = view.yaw;
        placement.view_pitch = view.pitch;
    } else if( realtime_player_position && player_motion.step ) {
        constexpr float degrees_per_radian = 180.f / 3.14159265359f;
        const auto &direction = player_motion.step->direction;
        placement.heading = std::atan2( direction[0], -direction[1] ) * degrees_per_radian;
    }
    auto frame_motion = player_motion;
    frame_motion.activities.stationary = !placement.relocated &&
                                         !fp3d_player_model::recent_player_step( player_motion.step, now );
    if( frame_motion.activities.one_shot ) {
        const bool door = frame_motion.activities.one_shot->action ==
                          fp3d_player_model::activity_action::door_interact;
        // The reach starts on the first rendered frame. Heavy native door
        // refreshes and model uploads must not consume it before playback.
        if( SDL_GetTicks() - player_activity_timestamp > ( door ? 4000u : 1200u ) ) {
            player_motion.activities.one_shot.reset();
            frame_motion.activities.one_shot.reset();
        }
    }
    if( camera_aim && !player_motion.death ) {
        frame_motion.activities.upper_body = fp3d_player_model::activity_action::aim;
        const auto aim_point = aiming::aim_tile();
        // A shoulder camera has continuous view angles. Snapping its avatar
        // back to a tile heading loses small horizontal camera movements.
        if( g && aim_point && overhead ) {
            placement.heading = player_heading_to( *aim_point ).value_or( placement.heading );
        }
    }
    const vehicle *driven_vehicle = nullptr;
    const bool live_driver = scene.rider && scene.rider->continuous && scene.rider->driver;
    if( live_driver && scene.rider->seated ) {
        placement.driver_seat_height = fp3d_vehicle::cabin_seat_surface;
    }
    if( scene.rider && !scene.rider->continuous && g && !player_motion.death &&
        get_avatar().controlling_vehicle ) {
        const auto &here = get_map();
        const auto part = here.veh_at( get_avatar().pos_bub( here ) );
        if( part && part->vehicle().player_in_control( here, get_avatar() ) ) {
            driven_vehicle = &part->vehicle();
            if( part->part_with_feature( "SEAT", true ) ) {
                placement.driver_seat_height = fp3d_vehicle::cabin_seat_surface;
            }
        }
    }
    if( !player_motion.death && ( face.sleeping || trying_to_sleep ) ) {
        frame_motion.activities.full_body = face.sleeping ? fp3d_player_model::activity_action::sleep :
                                            fp3d_player_model::activity_action::lie_down;
        frame_motion.activities.upper_body.reset();
        frame_motion.activities.one_shot.reset();
    } else if( live_driver && !player_motion.death ) {
        placement.heading = std::remainder( scene.rider->vehicle_angle + 90.f, 360.f );
        frame_motion.activities.full_body = scene.rider->moving ?
                                            fp3d_player_model::activity_action::driving :
                                            fp3d_player_model::activity_action::seated;
    } else if( driven_vehicle ) {
        const auto seat = boarded_camera.relative_to( scene.origin, now );
        placement.offset[0] = seat.x;
        placement.offset[2] = seat.y;
        const float vehicle_angle = units::to_degrees( driven_vehicle->pivot_rotation[0] );
        placement.heading = std::remainder( vehicle_angle + 90.f, 360.f );
        frame_motion.activities.full_body = driven_vehicle->velocity != 0 ?
                                            fp3d_player_model::activity_action::driving :
                                            fp3d_player_model::activity_action::seated;
    } else if( !player_motion.death ) {
        placement.swim_head_height = scene.swim_head_height;
        if( placement.swim_head_height ) {
            frame_motion.activities.full_body = !placement.relocated &&
                                                fp3d_player_model::recent_player_step( player_motion.step, now ) ?
                                                fp3d_player_model::activity_action::swim :
                                                fp3d_player_model::activity_action::tread_water;
        } else if( !peer_session && g && !aiming_input && get_avatar().activity ) {
            if( const auto work = survival_activity( get_avatar().activity ) ) {
                const auto &clip = fp3d_player_model::activity_clips[static_cast<unsigned>( work->action )];
                auto &layer = clip.mask == fp3d_player_model::activity_mask::upper_body ?
                              frame_motion.activities.upper_body : frame_motion.activities.full_body;
                layer = work->action;
                if( ( overhead || third_person_view ) && work->target ) {
                    placement.heading = player_heading_to( *work->target ).value_or( placement.heading );
                }
            } else {
                frame_motion.activities.full_body = workout_animation( get_avatar().activity );
            }
        }
    }
    if( !player_motion.death && !face.sleeping && !trying_to_sleep && !aiming_input ) {
        const bool replying = player_dialogue_reply && SDL_GetTicks() - *player_dialogue_reply < 1100;
        if( replying || player_dialogue_view() ) {
            frame_motion.activities.upper_body = replying ? fp3d_player_model::activity_action::talk :
                                                fp3d_player_model::activity_action::listen;
            if( ( overhead || third_person_view ) && player_dialogue_target ) {
                placement.heading = player_heading_to( *player_dialogue_target ).value_or( placement.heading );
            }
        }
        if( player_panel_view() ) {
            const auto action = player_panel_pose->action;
            const auto &clip = fp3d_player_model::activity_clips[static_cast<unsigned>( action )];
            auto &layer = clip.mask == fp3d_player_model::activity_mask::upper_body ?
                          frame_motion.activities.upper_body : frame_motion.activities.full_body;
            layer = action;
            if( ( overhead || third_person_view ) && player_panel_pose->target ) {
                placement.heading = player_heading_to( *player_panel_pose->target ).value_or( placement.heading );
            }
        }
    }
    // Use the live activity clock, including while the aim overlay is open.
    // Completion and cancellation both remove this layer on the next frame.
    if( !peer_session && g && !player_motion.death && !frame_motion.activities.full_body ) {
        const auto &act = get_avatar().activity;
        if( act && act.id().str() == "ACT_RELOAD" ) {
            const auto *reload = dynamic_cast<const reload_activity_actor *>( act.get_actor() );
            frame_motion.activities.reload_progress = fp3d_reload_ring::fraction(
                        reload && reload->is_ammunition_reload(), act.moves_total, act.moves_left );
            if( frame_motion.activities.reload_progress ) {
                const auto held = get_avatar().get_wielded_item();
                if( held && reload->changes_magazine_of( held.get_item() ) ) {
                    using fp3d_player_model::magazine_change;
                    frame_motion.activities.magazine = held->magazine_current() ?
                                                       magazine_change::swap : magazine_change::insert;
                }
            }
        }
    }
    const auto melee_pose = !player_motion.death && !face.sleeping && !trying_to_sleep &&
                            !driven_vehicle && !live_driver ?
                            player_melee_facing.sample( overhead && overhead_view, now ) : std::nullopt;
    if( melee_pose ) {
        placement.heading = melee_pose->heading;
        face.target = melee_pose->target;
    }
    secondary.heading = placement.heading;
    secondary.relocated = placement.relocated;
    if( placement.relocated ) {
        player_motion.step.reset();
        frame_motion.step.reset();
    }
    const auto air_offset = scene.rider ? boarded_camera.relative_to( scene.origin, now ) :
                            fp3d_camera::offset{ placement.offset[0], placement.offset[2] };
    const std::array<double, 2> air_position{ scene.origin.x() + static_cast<double>( air_offset.x ),
                                          scene.origin.y() + static_cast<double>( air_offset.y ) };
    secondary.planar_position = air_position;
    const auto air_elapsed = now - player_air_tick;
    if( !player_air_position || secondary.relocated || air_elapsed > 250 ) {
        player_air_velocity = {};
    } else if( air_elapsed > 0 ) {
        const auto &previous = *player_air_position;
        const float dt = air_elapsed * .001f;
        const float blend = dt / ( .13f + dt );
        const float east = std::clamp( static_cast<float>( air_position[0] - previous[0] ) / dt, -12.f, 12.f );
        const float south = std::clamp( static_cast<float>( air_position[1] - previous[1] ) / dt, -12.f, 12.f );
        const float square = east * east + south * south;
        const float along_motion = player_air_velocity[0] * east + player_air_velocity[2] * south;
        if( square > .01f && along_motion < 0.f ) {
            // Relative airflow should not point down the newly started step
            // while the old, opposite movement sample is being smoothed out.
            const float opposing = along_motion / square;
            player_air_velocity[0] -= opposing * east;
            player_air_velocity[2] -= opposing * south;
        }
        player_air_velocity[0] += blend * ( east - player_air_velocity[0] );
        player_air_velocity[2] += blend * ( south - player_air_velocity[2] );
    }
    player_air_tick = now;
    player_air_position = air_position;
    secondary.wind = avatar_wind( scene.weather, now, player_air_velocity );
    auto display = avatar_display_options();
    static const bool disable_pose_detail = env_enabled( "CDDA_FP3D_PLAYER_QA_FULL_POSE_RATE" );
    if( overhead && frame_tick && !disable_pose_detail && !scene.rider && !curtain_peek &&
        !camera_transition.active( now ) && !right_camera_dragging() &&
        !player_dialogue_view() && !player_panel_view() && !context_dropdown && !panel_input ) {
        const float aspect = static_cast<float>( display_extent.width ) / display_extent.height;
        if( const auto feet = fp3d_camera::project( view, aspect, placement.offset[0],
                              placement.offset[1], placement.offset[2] ) ) {
            // Use a closer point so an upright avatar tilted toward the eye
            // stays at full rate around the threshold.
            const float depth = ( *feet )[2] - 3.f * display.scale;
            if( depth > 0.f ) {
                display.pixels_per_meter = display_extent.width /
                                           ( 2.f * fp3d_camera::horizontal_tangent() * depth );
            }
        }
    }
    const bool first_person = !overhead && !third_body;
    const bool show_prop = !frame_motion.death && !face.sleeping && !trying_to_sleep &&
                           !scene.player_blind && ( first_person || !frame_motion.activities.full_body );
    if( gpu_live_world ) {
        gpu_live_world->avatar_renderer().select_held_item( show_prop ? scene.held_item_type : std::string{},
                scene.hud.held_two_handed );
    }
    const bool replace_avatar = gpu_live_world &&
                                gpu_live_world->update_player( get_option<std::string>( "FP3D_PLAYER_VRM" ),
                                        frame_motion, face, secondary, placement, display );
    if( replace_avatar && melee_pose ) {
        player_melee_facing.presented( now );
    }
    if( replace_avatar && player_motion.activities.one_shot ) {
        const auto action = player_motion.activities.one_shot->action;
        if( action != fp3d_player_model::activity_action::door_interact ||
            ( frame_motion.activities.one_shot && gpu_live_world->player_activity_available( action ) ) ) {
            player_motion.activities.one_shot.reset();
        }
    }
    // The compiler publishes an immutable set of evaluated properties for each revision.
    struct material_bindings {
        std::uint64_t revision = 0;
        std::optional<fp3d_iris::material_id_map> blocks, entities, items;
        bool basic = false;
        bool terrain = false;
        bool ground_cutout = false;
        bool water = false;
        bool shadow = false;
        bool hand = false;
    };
    static material_bindings bindings;
    if( !iris_ready ) {
        bindings = {};
    } else if( bindings.revision != iris->revision ) {
        bindings = {};
        bindings.revision = iris->revision;
        bool entities = false;
        for( const auto &stage : iris->stages ) {
            const auto &name = stage.program;
            bindings.basic |= name == "gbuffers_basic";
            bindings.terrain |= fp3d_shaderpacks::is_iris_terrain_program( name ) ||
                                name == "gbuffers_block" || name == "shadow_solid" || name == "shadow_cutout";
            bindings.ground_cutout |= name == "gbuffers_terrain" || name == "gbuffers_terrain_cutout";
            bindings.water |= name == "gbuffers_water" || name == "shadow_water";
            bindings.shadow |= fp3d_shaderpacks::is_iris_shadow_program( name );
            bindings.hand |= fp3d_shaderpacks::is_iris_hand_program( name );
            entities |= name == "gbuffers_entities";
        }
        const auto make_material_map = [&]( auto &map, const char *name ) {
            const auto found = iris->properties.materials.find( name );
            if( found != iris->properties.materials.end() ) {
                map.emplace( found->second );
            } else {
                map.emplace( std::vector<fp3d_iris::material_rule>{} );
            }
        };
        if( bindings.terrain || bindings.water || bindings.shadow ) {
            make_material_map( bindings.blocks, "block.properties" );
        }
        if( entities ) {
            make_material_map( bindings.entities, "entity.properties" );
            make_material_map( bindings.items, "item.properties" );
        }
    }
    const bool basic_native_lighting = gpu_live_world && !iris_ready;
    const bool native_sun = basic_native_lighting || replace_avatar || ( env_enabled( "CDDA_FP3D_VRM_QA_SHADOW" ) &&
                           fp3d_regression::iris_feature_qa_directory() );
    const auto rider_visual = scene.rider ? std::optional<fp3d_camera::offset>(
                                  boarded_camera.relative_to( scene.origin, now ) ) : std::nullopt;
    if( gpu_live_world && !get_option<bool>( "FP3D_EXPERIMENTAL_TERRAIN_THREAD" ) ) {
        live_terrain_index().cancel_background();
    }
    gpu_world_qa_pending = fp3d_gpu_world_qa::prepare( scene, view, overhead, width, height,
                           gpu_live_world != nullptr, iris_ready, iris_ready, native_sun,
                           gpu_live_world && construction_preview ? &*construction_preview : nullptr,
                           outline ? &*outline : nullptr,
                           gpu_live_world ? &live_terrain_index() : nullptr, reuse_material_slots,
                           !placement_view && panel_input && pickup_source_highlight ? &*pickup_source_highlight : nullptr,
                           curtain_peek ? &*curtain_peek : nullptr,
                           overhead ? fp3d_camera::open_structure_opacity( orbit_camera.distance ) : 1.f,
                           bindings.terrain ? &*bindings.blocks : nullptr,
                           bindings.entities ? &*bindings.entities : nullptr,
                           bindings.items ? &*bindings.items : nullptr,
                           bindings.water ? &*bindings.blocks : nullptr, bindings.basic, clear_glass,
                           bindings.shadow ? &*bindings.blocks : nullptr, replace_avatar,
                           replace_avatar && gpu_live_world->player_has_transparent_materials(), bindings.ground_cutout,
                           avatar_offset, external_avatar,
                           fp3d_horizons::selected_mode() == fp3d_horizons::mode::legacy,
                           horizons.visible(), fp3d_horizons::selected_mode() == fp3d_horizons::mode::advanced ?
                           get_option<int>( "FP3D_HORIZONS_DISTANCE" ) : 0, basic_native_lighting,
                           rider_visual ? &*rider_visual : nullptr, avatar_opacity,
                           iris_ready && iris->verified_opaque_camera_coverage,
                           walk_sprites ? &world_sprite_steps : nullptr, SDL_GetTicks(),
                           animate_creatures ? &world_creature_steps : nullptr,
                           iris_ready && bindings.shadow ? &iris->properties.shadow_bounds : nullptr,
                           get_option<bool>( "FP3D_HORIZONS_SHADOWS" ),
                           replace_avatar ? &gpu_live_world->avatar_renderer() : nullptr,
                           animate_creatures && fp3d_materials::supports_monster_falls(), animate_creatures,
                           animate_creatures && fp3d_materials::supports_monster_falls(),
                           animate_creatures && fp3d_materials::supports_monster_falls(), peer_session );
    if( gpu_world_qa_pending ) {
        // Geometry, material slots and simple native lighting are prepared
        // together. Do not switch to a newly published pack during submission.
        if( iris_ready ) {
            gpu_world_qa_pending->iris_lighting_revision = iris->revision;
        }
        if( fp3d_regression::sampling_gpu_buffers() ) {
            fp3d_regression::observe_scene_changes( scene, gpu_world_qa_pending->material_revision,
                    gpu_world_qa_pending->iris_lighting_revision.value_or( 0 ) );
        }
        horizons_materials_dirty = false;
        // Depth-tested world effects also belong to native-resolution frames.
        prepare_world_projectiles( *gpu_world_qa_pending, scene.origin );
        if( gpu_live_world && ( upscale != fp3d_upscale::method::off || framegen ) ) {
            const unsigned view_mode = overhead ? 2 : third_person_view ? 3 : 1;
            const bool reset = death_camera || ( frame_tick && camera_transition.active( *frame_tick ) );
            gpu_live_world->prepare_upscaler( *gpu_world_qa_pending, upscale, display_extent, view_mode,
                                              reset, framegen );
        }
    }
    if( !gpu_world_qa_pending ) {
        DebugLog( D_WARNING, D_MAIN ) << "fp3d: GPU world has no eligible terrain geometry";
    } else if( first_person && !frame_motion.death ) {
        const float strike = held_item_strike( now );
        const bool thrust = modern_reach::active() || ( thrust_swing && strike > 0.f );
        const bool hands = show_prop && replace_avatar && fp3d_gpu_world_qa::prepare_model_hands(
                               *gpu_world_qa_pending, gpu_live_world->avatar_renderer(), scene.held_item,
                               strike, thrust, camera_aim, !frame_motion.activities.stationary, now );
        gpu_world_qa_pending->hide_hand = replace_avatar && !show_prop;
        if( !hands && !gpu_world_qa_pending->hide_hand && bindings.hand && scene.held_item ) {
            fp3d_gpu_world_qa::prepare_iris_hand( *gpu_world_qa_pending, *scene.held_item, view, strike, thrust );
        }
    }
}

void capture_gpu_world_qa( avatar &you, const map &here )
{
    if( !gpu_world_qa_requested() ) { return; }
    gpu_world_qa_attempted = true;
    const bool overhead = !env_enabled( "CDDA_FP3D_GPU_WORLD_QA_FIRST_PERSON" );
    const auto scene = fp3d_snapshot::capture_camera_reusing( you, here, nullptr,
                       fp3d_snapshot::render_above, fp3d_snapshot::render_below, overhead );
    const auto confirmed_eye = scene.player_eye();
    const fp3d_camera::pose view = overhead ?
                                   fp3d_camera::orbit_pose( orbit_camera, confirmed_eye.x, confirmed_eye.y,
                                           scene.rider ? scene.rider->deck_elevation : 0.f ) :
                                   fp3d_camera::pose{ yaw, pitch, confirmed_eye };
    prepare_gpu_world( scene, view, overhead );
}

void gpu_world_qa_after_present( bool presented )
{
    const bool midpoint = gpu_live_world && gpu_live_world->finish_framegen_presentation( presented );
    // Gameplay picking stays tied to the last real camera, not an interpolated image.
    gpu_views.finish_present( presented && !midpoint );
    if( midpoint ) {
        return;
    }
    if( !presented ) {
        if( gpu_live_world ) {
            pending_gpu_view.reset();
            gpu_world_qa_pending.reset();
        }
        return;
    }
    if( gpu_world_qa_composited && gpu_world_qa_preview ) {
        SDL_WaitForGPUIdle( gpu_world_qa_preview->device() );
        gpu_world_qa_preview.reset();
    }
    if( !gpu_world_qa_pending ) return;
    if( gpu_live_world ) {
        const auto &iris = fp3d_shaderpacks::poll_iris_compilation();
        using lighting_path = fp3d_gpu_world_qa::world_lighting_submission;
        const bool compiled = !iris.running && iris.diagnostics.empty() && !iris.stages.empty();
        const auto lighting = fp3d_gpu_world_qa::world_lighting_for_frame(
                                  gpu_world_qa_pending->iris_lighting_revision,
                                  compiled ? std::optional<std::uint64_t>( iris.revision ) : std::nullopt );
        const bool iris_ready = lighting == lighting_path::pack;
        if( lighting == lighting_path::discard && g ) {
            g->invalidate_main_ui_adaptor();
        }
        const bool matching_view = lighting != lighting_path::discard && ( active() || player_dialogue_view() ||
                                     ( panel_input && turn_based() ) ) &&
                                   ( in_world || preloading_iris ) && latest_scene && pending_gpu_view &&
                                   pending_gpu_view->render_generation == latest_scene->render_generation &&
                                   pending_gpu_view->overhead == visual_overhead();
        bool ready = matching_view && gpu_live_world->ready();
        // A speculative build can finish just before the previous GPU fence.
        // Give that work a bounded chance to submit instead of throwing away
        // the entire gathered scene. Never wait for an unbounded GPU stall.
        if( matching_view && !ready && iris_ready && in_world && !panel_input &&
            !preloading_iris && !framegen_requested() &&
            ( peer_session || ( g && get_creature_tracker().continuous_projection() ) ) ) {
            fp3d_regression::turn_probe retry( "gpu_submit_fence_retry" );
            const Uint64 deadline = SDL_GetTicksNS() + 4'500'000;
            do {
                SDL_DelayNS( 250'000 );
                ready = gpu_live_world->ready();
            } while( !ready && SDL_GetTicksNS() < deadline );
        }
        if( matching_view && !ready ) {
            fp3d_regression::turn_probe deferred( "gpu_submit_deferred_fence" );
        }
        if( ready ) {
            gpu_live_world->collect_auxiliary( get_option<bool>( "FP3D_EXPERIMENTAL_TERRAIN_THREAD" ) );
            const bool iris_water = iris_ready &&
                                    std::any_of( iris.stages.begin(), iris.stages.end(), []( const auto &stage ) {
                return stage.program == "gbuffers_water";
            } ) && std::any_of( gpu_world_qa_pending->reflective_batches.begin(),
                                gpu_world_qa_pending->reflective_batches.end(), []( const auto &entry ) {
                return fp3d_gpu_world_qa::is_water( entry.surface );
            } );
            const bool iris_terrain = iris_ready &&
                                       std::any_of( iris.stages.begin(), iris.stages.end(), []( const auto &stage ) {
                return fp3d_shaderpacks::is_iris_terrain_program( stage.program ) ||
                       fp3d_shaderpacks::is_iris_model_program( stage.program );
            } );
            const bool iris_eye_light = iris_ready && iris.needs_eye_brightness;
            std::array<int, 2> eye_brightness{};
            if( iris_ready && ( iris_water || gpu_world_qa_pending->has_iris_glass || iris_terrain ||
                                iris_eye_light ) ) {
                if( !world_lights ) {
                    world_lights.emplace();
                }
                auto &[light_generation, lighting_cache, peer_geometry, peer_exposure, gpu_volume,
                       volume_origin, surface_geometry, surface_viewer, surface_cache] = *world_lights;
                const auto &block = lighting_cache.lights().block;
                const auto &sky = lighting_cache.lights().sky;
                const auto &surface_lights = surface_cache.levels();
                if( light_generation != light_inputs_generation ) {
                    fp3d_regression::turn_probe light_timing( "iris_capture_air_and_sky" );
                    constexpr float native_emission_at_full_block_light = 15.f;
                    if( peer_session ) {
                        // A network scene must never inherit local air or sample the local map.
                        if( !peer_geometry || peer_geometry != latest_scene->geometry_generation ) {
                            peer_exposure = fp3d_multiplayer::peer_sky_exposure( *latest_scene );
                            peer_geometry = latest_scene->geometry_generation;
                        }
                        light_timing.stage( "iris_propagate_light" );
                        lighting_cache.update( *latest_scene, native_emission_at_full_block_light,
                                               {}, peer_exposure );
                    } else {
                        const auto &inputs = native_sky_sampling.sample_scene( *latest_scene, get_map() );
                        if( inputs.reused ) {
                            fp3d_regression::stage_sample( "iris_air_and_sky_reused", 0 );
                        }
                        light_timing.stage( "iris_propagate_light" );
                        lighting_cache.update( *latest_scene, native_emission_at_full_block_light,
                                               inputs.receiver_air, inputs.exposed );
                    }
                    const auto &update = lighting_cache.last_update();
                    if( update.topology_patched ) {
                        fp3d_regression::stage_sample( "iris_visibility_patch", 0 );
                    }
                    const bool changed = update.block_changed || update.sky_changed;
                    // Packed volumes contain world-space levels. Retain their
                    // immutable storage across unrelated entity/HUD updates.
                    if( changed || volume_origin != latest_scene->origin ) {
                        gpu_volume.reset();
                        volume_origin.reset();
                    }
                    // Shutter receivers depend on physical wall and window
                    // neighbours. Their light levels still follow every solve.
                    const unsigned surface_layout = latest_scene->terrain_layout_generation ?
                                                    latest_scene->terrain_layout_generation : latest_scene->geometry_generation;
                    if( !surface_geometry || surface_geometry != surface_layout ) {
                        surface_cache.rebuild( *latest_scene );
                        surface_viewer.reset();
                    } else if( changed ) {
                        surface_viewer.reset();
                    }
                    surface_geometry = surface_layout;
                    light_generation = light_inputs_generation;
                }
                if( iris_water ) {
                    fp3d_gpu_world_qa::assign_iris_water_lights( *gpu_world_qa_pending, latest_scene->origin, block, sky );
                }
                if( gpu_world_qa_pending->has_iris_glass ) {
                    fp3d_gpu_world_qa::assign_iris_glass_lights( *gpu_world_qa_pending, latest_scene->origin, block, sky );
                }
                if( iris_terrain ) {
                    fp3d_regression::turn_probe light_timing( "iris_stage_resident_light" );
                    const auto &eye = pending_gpu_view->camera.eye;
                    const auto viewer = latest_scene->origin + tripoint_rel_ms(
                                            static_cast<int>( std::floor( eye.x ) ),
                                            static_cast<int>( std::floor( eye.y ) ), 0 );
                    if( surface_viewer != viewer ) {
                        if( surface_cache.update( lighting_cache.lights(), viewer, !surface_viewer ) ) {
                            gpu_volume.reset();
                            volume_origin.reset();
                        }
                        surface_viewer = viewer;
                    }
                    const auto &receivers = surface_lights ? *surface_lights : lighting_cache.lights();
                    if( gpu_world_qa_pending->resident_instance_count && !volume_origin ) {
                        fp3d_regression::turn_probe pack_timing( "iris_pack_light_volume" );
                        gpu_volume = fp3d_iris::capture_light_volume( latest_scene->origin, receivers.block, receivers.sky );
                        volume_origin = latest_scene->origin;
                    }
                    gpu_world_qa_pending->iris_gpu_resident_lights = gpu_volume &&
                        gpu_live_world->prepare_resident_iris_lights( *gpu_world_qa_pending, latest_scene->origin, *gpu_volume );
                    light_timing.stage( "iris_assign_terrain_light" );
                    fp3d_gpu_world_qa::assign_iris_terrain_lights( *gpu_world_qa_pending, latest_scene->origin,
                            receivers.block, receivers.sky );
                }
                if( iris_eye_light ) {
                    eye_brightness = fp3d_iris::eye_brightness_at( latest_scene->origin, block, sky );
                }
                if( fp3d_regression::iris_feature_qa_directory() ) {
                    pending_gpu_view->iris_feature.light_cells = static_cast<unsigned>( block.size() );
                }
            }
            std::optional<bool> camera_underwater;
            if( iris_ready && !death_camera && !overhead_view &&
                ( third_person_view || ( transition_third && pending_gpu_view->camera_transition ) ) ) {
                camera_underwater = third_camera_eye_underwater( pending_gpu_view->camera.eye );
            }
            const auto scene_time = peer_session ? time_point::from_turn( peer_scene_turn ) : calendar::turn;
            const fp3d_gpu_world_qa::live_world::iris_frame_source iris_source{ *latest_scene,
                pending_gpu_view->camera,
                iris_ready ? fp3d_iris::read_world_clock( scene_time ) : fp3d_iris::world_clock{},
                eye_brightness, pending_gpu_view->camera_transition, camera_underwater
            };
            const auto result = gpu_live_world->submit( *gpu_world_qa_pending, nullptr,
                                iris_ready ? &iris : nullptr, &iris_source );
            if( result == fp3d_gpu::submission_result::submitted ) {
                static std::uint64_t submission = 0;
                pending_gpu_view->submission = ++submission;
                if( fp3d_regression::iris_feature_qa_directory() ) {
                    auto &feature = pending_gpu_view->iris_feature;
                    const auto &world = *gpu_world_qa_pending;
                    feature.furniture = world.furniture_count;
                    feature.wheels = world.vehicle_geometry.wheels;
                    feature.auxiliary_tiles = static_cast<unsigned>( fp3d_materials::auxiliary_tiles().size() );
                    feature.vehicle_batches = static_cast<unsigned>( std::count_if( world.batches.begin(),
                    world.batches.begin() + world.opaque_batches, [&]( const auto &draw ) {
                        return !draw.resident && draw.iris_model_id &&
                               world.iris_vehicle_instances.count( draw.first_instance );
                    } ) );
                }
                gpu_views.submit( *pending_gpu_view );
                restore_placement_frame = false;
                if( ( curtain_peek || ( panel_input && !player_panel_view() ) ) && g ) {
                    g->invalidate_main_ui_adaptor();
                }
                if( selftest ) {
                    ++frames;
                }
            } else if( result == fp3d_gpu::submission_result::failed ) {
                if( iris_ready ) {
                    fp3d_shaderpacks::report_iris_gpu_frame( iris.revision, false, SDL_GetError() );
                }
                DebugLog( D_WARNING, D_MAIN ) << "fp3d: native GPU world submission failed: " << SDL_GetError();
            }
        }
        pending_gpu_view.reset();
        gpu_world_qa_pending.reset();
        return;
    }
    const char *path = std::getenv( "CDDA_FP3D_GPU_WORLD_QA_PATH" );
    if( !path || !*path || !fp3d_gpu_world_qa::render_after_present( renderer,
            *gpu_world_qa_pending, path, gpu_world_composite_path() ? &gpu_world_qa_preview : nullptr ) ) {
        DebugLog( D_WARNING, D_MAIN ) << "fp3d: GPU_WORLD_QA failed: " << SDL_GetError();
    }
    gpu_world_qa_pending.reset();
}

void publish_camera( avatar &you, const map &here, bool cut_overhead )
{
    // Other UI invalidations can still request a native redraw on an idle
    // step. Keep visibility preparation live and reuse only the owned scene.
    const bool reuse = fp3d_performance::camera_gate && fp3d_performance::camera_gate->consume_reuse();
    if( reuse && latest_scene && !curtain_peek && !latest_scene->player_blind &&
        !queued_walk_center && !pointer_room && !latest_scene->pointer_room &&
        latest_scene->camera_geometry && latest_scene->camera_cutaway == cut_overhead &&
        latest_scene->origin == you.pos_abs() && !you.is_blind() &&
        latest_scene->player_crouching == ( you.is_crouching() ||
                ( get_creature_tracker().continuous_projection() && you.has_effect( efftype_id( "downed" ) ) ) ) &&
        latest_scene->player_underwater == you.is_underwater() ) {
        return;
    }
    fp3d_regression::turn_probe probe( "snapshot_publish_camera" );
    const bool native_peek = curtain_peek.has_value();
    cut_overhead |= native_peek;
    const bool reveal = native_peek;
    publish( fp3d_snapshot::capture_camera_reusing( you, here,
             latest_scene ? &*latest_scene : nullptr,
             fp3d_snapshot::render_above, fp3d_snapshot::render_below, cut_overhead, reveal, native_peek, pointer_room ) );
    turn_redraw_request.satisfied();
    queued_walk_center.reset();
}

void invalidate_horizons_region( const tripoint_abs_ms &position )
{
    horizons.invalidate( position );
}

void start_iris_world_loading()
{
    if( !test_mode && gpu_live_world && view_3d() && fp3d_shaderpacks::selected() != "off" ) {
        fp3d_shaderpacks::poll_iris_compilation();
    }
}

bool iris_load_overlay_visible()
{
    return in_world && gpu_live_world && !preloading_iris;
}

void finish_iris_world_loading()
{
    using phase = fp3d_shaderpacks::iris_load_phase;
    if( test_mode || !gpu_live_world || !view_3d() || fp3d_shaderpacks::selected() == "off" ) {
        return;
    }
    auto progress = fp3d_shaderpacks::loading_progress();
    restore_on_out_of_scope restore_preloading( preloading_iris );
    preloading_iris = true;
    on_out_of_scope close_loading( []() { loading_ui::end_startup(); } );
    loading_ui::begin_startup( fp3d_shaderpacks::loading_label( progress ) );
    Uint64 deadline = SDL_GetTicks() + ( progress.phase == phase::compiling ? 120000 : 15000 );
    while( progress.phase != phase::failed && view_3d() ) {
        const auto revision = fp3d_shaderpacks::poll_iris_compilation().revision;
        if( progress.phase == phase::ready && gpu_live_world->iris_slots_ready( revision ) ) {
            if( gpu_live_world->wait_for_current_frame() ) {
                SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris world loading complete (revision %llu)",
                             static_cast<unsigned long long>( revision ) );
                return;
            }
            fp3d_shaderpacks::fail_iris_load( SDL_GetError() );
            break;
        }
        if( SDL_GetTicks() >= deadline ) {
            fp3d_shaderpacks::fail_iris_load( "Timed out waiting for Iris world loading to advance" );
            break;
        }
        loading_ui::set_stage( fp3d_shaderpacks::loading_label( progress ) );
        loading_ui::update();
        SDL_Delay( 20 );
        const auto next = fp3d_shaderpacks::loading_progress();
        if( next.phase != progress.phase || next.completed != progress.completed ||
            next.total != progress.total ) {
            deadline = SDL_GetTicks() + ( next.phase == phase::compiling ? 120000 : 15000 );
        }
        progress = next;
    }
    progress = fp3d_shaderpacks::loading_progress();
    if( progress.phase == phase::failed ) {
        SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris world loading fell back to native: %s",
                     progress.error.c_str() );
        add_msg( m_warning, fp3d_ui::text( "Shader pack failed to load. Using native 3D. See F5 settings for diagnostics.", "光影包加载失败，已使用原生 3D。可在 F5 设置中查看诊断。" ) );
    }
}

void begin_action()
{
    fp3d_regression::action_boundary();
    accepted_walk.reset();
}

void record_monster_hit( fp3d_monster_hit::identity actor, bool killed )
{
    if( latest_scene && view_3d() ) {
        fp3d_monster_hit::start( actor, *latest_scene, killed, fp3d_monster_hit::clock::now() );
    }
}

void record_hit( const tripoint_abs_ms &position, int damage )
{
    if( !view_3d() || damage <= 0 ) {
        return;
    }
    const unsigned now = SDL_GetTicks();
    recent_hits.erase( std::remove_if( recent_hits.begin(), recent_hits.end(), [&]( const auto & hit ) {
        return now - hit.at > 1250;
    } ), recent_hits.end() );
    if( recent_hits.size() >= 8 ) {
        recent_hits.erase( recent_hits.begin() );
    }
    recent_hits.push_back( { position, now } );
}

float hit_flash( const tripoint_abs_ms &position )
{
    const unsigned now = SDL_GetTicks();
    for( auto it = recent_hits.rbegin(); it != recent_hits.rend(); ++it ) {
        if( it->position == position && now - it->at < 260 ) {
            return 1.0f - ( now - it->at ) / 260.0f;
        }
    }
    return 0.0f;
}

void melee_swing()
{
    // Start on the first displayed frame, after native combat/world processing.
    thrust_swing = false;
    swing_pending = true;
}

bool character_actions_available()
{
    return view_3d() && in_world && g && !player_motion.death && gpu_live_world &&
           !get_option<std::string>( "FP3D_PLAYER_VRM" ).empty() &&
           gpu_live_world->player_activity_available( fp3d_player_model::activity_action::nod_yes );
}

void player_activity_started( const fp3d_player_model::activity_action action,
                              const std::optional<tripoint_abs_ms> target )
{
    if( !enabled || !in_world || !g || player_motion.death ) {
        return;
    }
    const auto now = SDL_GetTicks();
    player_motion.activities.one_shot = fp3d_player_model::activity_event{ action, ++player_activity_sequence };
    player_activity_timestamp = now;
    const auto heading = target ? player_heading_to( *target ) : std::nullopt;
    if( heading ) {
        player_location.preserve_heading( *heading, now );
    }
    using activity = fp3d_player_model::activity_action;
    if( heading && overhead_view && ( action == activity::unarmed_punch || action == activity::melee ||
                                     action == activity::melee_stab || action == activity::melee_blunt ||
                                     action == activity::melee_thrust ) ) {
        const auto delta = *target - get_avatar().pos_abs();
        player_melee_facing.queue( { static_cast<float>( delta.x() ),
                                     delta.z() * fp3d_camera::floor_height + fp3d_camera::eye_height * .65f,
                                     static_cast<float>( delta.y() ) }, now );
    }
    static const bool trace_activity = std::getenv( "CDDA_FP3D_VRM_QA_STATE" ) != nullptr;
    if( trace_activity ) {
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: queued player activity %s (%llu, yaw=%.1f)",
                     fp3d_player_model::activity_clips[static_cast<unsigned>( action )].name.data(),
                     static_cast<unsigned long long>( player_activity_sequence ), heading.value_or( -1.f ) );
    }
}

void player_water_poured( const item &liquid, const tripoint_bub_ms &point )
{
    if( !enabled || !in_world || !g || liquid.charges <= 0 ) {
        return;
    }
    static const itype_id water( "water" );
    static const itype_id clean_water( "water_clean" );
    if( liquid.typeId() != water && liquid.typeId() != clean_water ) {
        return;
    }
    const map &here = get_map();
    if( here.has_flag_furn( ter_furn_flag::TFLAG_PLANT, point ) ||
        here.has_flag( ter_furn_flag::TFLAG_PLANTABLE, point ) ) {
        player_activity_started( fp3d_player_model::activity_action::water, here.get_abs( point ) );
    }
}

void set_player_dialogue_target( std::optional<tripoint_abs_ms> target )
{
    player_dialogue_target = target;
}

void player_dialogue_replied()
{
    if( player_dialogue_view() ) {
        player_dialogue_reply = SDL_GetTicks();
    }
}

static float player_storage_height( const tripoint_abs_ms &target, bool cargo )
{
    if( cargo ) {
        return .85f;
    }
    if( !latest_scene ) {
        return 0.f;
    }
    const auto found = std::find_if( latest_scene->cells.begin(), latest_scene->cells.end(),
    [&]( const fp3d_snapshot::cell &cell ) {
        return cell.position == target && cell.known == fp3d_snapshot::knowledge::visible;
    } );
    return found != latest_scene->cells.end() && found->furniture ?
           fp3d_furniture::item_surface( found->furniture->shape ) : 0.f;
}

void set_player_panel_pose( bool thinking, std::optional<tripoint_abs_ms> search_target, bool cargo )
{
    using action = fp3d_player_model::activity_action;
    if( search_target && enabled && in_world ) {
        const auto height = player_storage_height( *search_target, cargo );
        const auto clip = height < .24f ? action::kneeling_work :
                          height < .7f ? action::search : action::standing_work;
        player_panel_pose = activity_pose{ clip, search_target };
    } else if( thinking ) {
        player_panel_pose = activity_pose{ action::think, std::nullopt };
    } else {
        player_panel_pose.reset();
    }
}

void player_pickup_finished( const tripoint_abs_ms &target, bool cargo )
{
    using action = fp3d_player_model::activity_action;
    if( enabled && in_world ) {
        player_activity_started( player_storage_height( target, cargo ) >= .5f ? action::pick_up_high :
                                 action::pick_up_low, target );
    }
}

void player_place_finished( const tripoint_abs_ms &target, bool cargo )
{
    using action = fp3d_player_model::activity_action;
    if( enabled && in_world ) {
        player_activity_started( player_storage_height( target, cargo ) >= .5f ?
                                 action::put_down_high : action::put_down_low, target );
    }
}

void movement_finished( const tripoint_abs_ms &before, const tripoint_abs_ms &after,
                        const tripoint_rel_ms &expected )
{
    if( !requested() || expected == tripoint_rel_ms::zero ) {
        return;
    }
    if( after - before == expected ) {
        accepted_walk = after;
    } else {
        // Blocked movement must not interrupt the last confirmed animation in
        // any 3D view. Actual redirected movement still resets the follower.
        if( after == before ) {
            return;
        }
        camera.reset();
        camera.confirm( after, SDL_GetTicks(), false, true );
    }
}

void notify_player_step( const tripoint_abs_ms &before, const tripoint_abs_ms &after,
                         const bool running, const bool crouching )
{
    if( before != after && !player_motion.death ) {
        player_melee_facing = {};
        using action = fp3d_player_model::player_action;
        const auto now = SDL_GetTicks();
        const auto mode = crouching ? action::crouch_walk : running ? action::run : action::walk;
        if( player_location.move( { before.x(), before.y(), before.z() },
                                  { after.x(), after.y(), after.z() }, mode, now ) ) {
            player_motion.step = fp3d_player_model::successful_step{ now, mode,
                { static_cast<float>( after.x() - before.x() ), static_cast<float>( after.y() - before.y() ) } };
        } else {
            player_motion.step.reset();
        }
    }
}

static void begin_death_camera()
{
    player_motion.death = SDL_GetTicks();
    player_motion.step.reset();
    if( test_mode || !view_3d() || !gpu_live_world || !latest_scene || !renderer ||
        ( !in_world && !peer_session ) ) {
        return;
    }
    const auto start = SDL_GetTicks();
    death_camera = death_camera_state{ camera_pose( static_cast<unsigned>( start ) ),
                                      preferred_camera(), latest_scene->origin, start, orbit_camera.distance };
}

bool advance_room_death()
{
    if( !player_motion.death ) {
        begin_death_camera();
    }
    // Unlike a standalone death, keep the multiplayer event pump running.
    return !death_camera || SDL_GetTicks() - death_camera->started >= death_cinematic_ms;
}

void notify_player_death()
{
    if( player_motion.death ) {
        return;
    }
    begin_death_camera();
    if( !death_camera ) {
        return;
    }
    const auto start = death_camera->started;
    // Presentation-only: input is consumed here, never dispatched to a game turn.
    input_context ctxt( "FP3D_DEATH_CINEMATIC" );
    ctxt.register_action( "QUIT" );
    ctxt.register_action( "TEXT.CONFIRM" );
    ctxt.register_action( "SELECT" );
    ctxt.set_timeout( 16 );
    set_input_context( "FP3D_DEATH_CINEMATIC" );
    while( SDL_GetTicks() - start < death_cinematic_ms ) {
        refresh_display();
        const std::string action = ctxt.handle_input();
        if( action == "QUIT" || action == "TEXT.CONFIRM" || action == "SELECT" ) {
            break;
        }
    }
    // The subsequent modal copies the last composed view, not a new turn.
    death_camera.reset();
}

void cancel_player_death()
{
    death_camera.reset();
    player_motion.finish_death( [] {
        if( gpu_live_world ) {
            gpu_live_world->reset_player_playback();
        }
    } );
    if( g ) {
        g->invalidate_main_ui_adaptor();
    }
}

static void replay_vrm_right_drag( const std::uint64_t now )
{
    static const bool enabled = env_enabled( "CDDA_FP3D_VRM_QA_DRAG" );
    if( !enabled || !fp3d_regression::iris_feature_qa_directory() || !g || !window ||
        !world_input || !latest_scene || SDL_GetKeyboardFocus() != window ) {
        return;
    }
    enum class phase { start, drag, released, done };
    static phase state = phase::start;
    static std::uint64_t changed = 0;
    static fp3d_vrm::player_cell origin{};
    static int moves = 0;
    static int turn = 0;
    static float starting_heading = 0.f;
    static float released_heading = 0.f;
    if( state == phase::done ) {
        return;
    }
    if( !overhead() ) {
        toggle_camera();
        changed = now;
        return;
    }
    const auto tile = get_avatar().pos_abs();
    const fp3d_vrm::player_cell cell{ tile.x(), tile.y(), tile.z() };
    const auto mouse_button = [&]( SDL_EventType type, float x, float y ) {
        SDL_Event event{};
        event.button.type = type;
        event.button.windowID = SDL_GetWindowID( window );
        event.button.button = SDL_BUTTON_RIGHT;
        event.button.x = x;
        event.button.y = y;
        process_event( event );
    };
    int width = 0;
    int height = 0;
    SDL_GetWindowSize( window, &width, &height );
    const float x = width * .86f;
    const float y = height * .64f;
    if( state == phase::start && now - changed >= 700 ) {
        origin = cell;
        moves = get_avatar().get_moves();
        turn = to_turn<int>( calendar::turn );
        starting_heading = player_location.update( cell, now ).heading;
        mouse_button( SDL_EVENT_MOUSE_BUTTON_DOWN, width * .52f, height * .62f );
        SDL_Event drag{};
        drag.motion.type = SDL_EVENT_MOUSE_MOTION;
        drag.motion.windowID = SDL_GetWindowID( window );
        drag.motion.state = SDL_BUTTON_RMASK;
        drag.motion.x = x;
        drag.motion.y = y;
        process_event( drag );
        changed = now;
        state = phase::drag;
    } else if( state == phase::drag ) {
        update_pointer( x, y );
        if( now - changed >= 750 ) {
            mouse_button( SDL_EVENT_MOUSE_BUTTON_UP, x, y );
            changed = now;
            state = phase::released;
        }
    } else if( state == phase::released && now - changed >= 220 ) {
        const auto heading = player_location.update( cell, now ).heading;
        if( now - changed < 440 ) {
            released_heading = heading;
            return;
        }
        const bool still = cell == origin && get_avatar().get_moves() == moves &&
                           to_turn<int>( calendar::turn ) == turn;
        const bool retained = std::abs( std::remainder( heading - released_heading, 360.f ) ) < .2f;
        const bool turned = std::abs( std::remainder( heading - starting_heading, 360.f ) ) > 10.f;
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM right drag QA: heading %.1f -> %.1f, stationary=%d retained=%d menu=%d result=%s",
                     starting_heading, heading, still, retained, secondary_select_pending,
                     still && retained && turned && !secondary_select_pending ? "passed" : "failed" );
        state = phase::done;
    }
}

static void replay_vrm_view_switches( const std::uint64_t now )
{
    static const bool enabled = env_enabled( "CDDA_FP3D_VRM_QA_VIEW" );
    if( !enabled || !fp3d_regression::iris_feature_qa_directory() || !world_input || !gpu_live_world ||
        !window || SDL_GetKeyboardFocus() != window ) {
        return;
    }
    constexpr unsigned count = 24;
    static unsigned switches = 0;
    static unsigned views = 0;
    static std::uint64_t next = 0;
    static fp3d_player_model::player_frame_stamp first;
    static bool consistent = true;
    if( switches > count || now < next ) {
        return;
    }
    const auto stamp = gpu_live_world->player_frame_stamp();
    if( first.instance == 0 ) {
        if( stamp.instance == 0 || stamp.poses < 10 ) {
            return;
        }
        first = stamp;
    }
    views |= 1u << static_cast<unsigned>( preferred_camera() );
    consistent = consistent && stamp.instance == first.instance;
    if( switches++ == count ) {
        const bool passed = consistent && views == 7 && stamp.poses > first.poses + count;
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER,
                     "fp3d: VRM F6 QA: %u transitions, views=%u, one instance=%d, %llu pose updates, result=%s",
                     count, views, consistent, static_cast<unsigned long long>( stamp.poses - first.poses ),
                     passed ? "passed" : "failed" );
        return;
    }
    SDL_Event event{};
    event.key.type = SDL_EVENT_KEY_DOWN;
    event.key.windowID = SDL_GetWindowID( window );
    event.key.key = SDLK_F6;
    event.key.scancode = SDL_SCANCODE_F6;
    event.key.down = true;
    consistent = process_event( event ) && consistent;
    event.key.type = SDL_EVENT_KEY_UP;
    event.key.down = false;
    process_event( event );
    next = now + ( switches <= 18 ? 110 : 420 );
}

// Replay repeat events only in the isolated feature QA scenario. This
// exercises the regular keyboard/input and turn loop, not an auto-path.
static void replay_walk_key_qa()
{
    static const bool enabled_qa = env_enabled( "CDDA_FP3D_QA_HOLD_REPLAY" );
    if( !enabled_qa || !window || !world_presentation_paced() ||
        !fp3d_regression::iris_feature_qa_directory() ) {
        return;
    }
    static Uint64 due = SDL_GetTicks() + 2400;
    static unsigned edge = 0;
    constexpr unsigned group = 9;
    if( edge >= 18 * group || SDL_GetTicks() < due ) {
        return;
    }
    const bool down = edge % group != group - 1;
    const bool reverse = ( edge / group ) % 2 != 0;
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.windowID = SDL_GetWindowID( window );
    event.key.key = reverse ? SDLK_A : SDLK_D;
    event.key.scancode = reverse ? SDL_SCANCODE_A : SDL_SCANCODE_D;
    event.key.down = down;
    event.key.repeat = down && edge % group != 0;
    if( SDL_PushEvent( &event ) ) {
        ++edge;
        due = SDL_GetTicks() + ( down ? 52 : 30 );
    }
}

bool tick()
{
    sync_mouse();
    replay_walk_key_qa();
    static uint64_t last_pan = 0;
    const uint64_t now = SDL_GetTicks();
    replay_vrm_right_drag( now );
    replay_vrm_view_switches( now );
    static const bool shadow_qa = env_enabled( "CDDA_FP3D_VRM_QA_SHADOW" );
    if( shadow_qa && fp3d_regression::iris_feature_qa_directory() && latest_scene && !overhead() &&
        !third_person_view ) {
        static const auto start = latest_scene->origin;
        static bool aligned = false;
        const auto delta = latest_scene->origin - start;
        if( !aligned && std::abs( delta.x() ) + std::abs( delta.y() ) >= 3 ) {
            constexpr float degrees = 180.f / 3.14159265359f;
            yaw = std::atan2( -latest_scene->sky.sun_x, latest_scene->sky.sun_z ) * degrees;
            pitch = 67.f;
            aligned = true;
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM shadow QA looking along native sun projection (%.1f deg)", yaw );
        }
    }
    const bool live_pan = overhead() && ( peer_session || realtime_player_position );
    if( now - last_pan >= ( live_pan ? 1u : 16u ) ) {
        // The realtime loop can present several frames between motion events.
        // Sample the free cursor while held, without synthesizing a gameplay click.
        if( camera_drag.holding() && live_pan ) {
            if( !world_pointer_input() || peer_modal || fp3d_multiplayer::chat::typing() ) {
                camera_drag.cancel();
                peer_secondary_start.reset();
            } else {
                float x = 0;
                float y = 0;
                if( SDL_GetMouseState( &x, &y ) & SDL_BUTTON_RMASK ) {
                    camera_drag.move( point( x, y ) );
                    update_pointer( x, y );
                } else if( camera_drag.realtime_dragging() ) {
                    // A HUD element can consume the release before it reaches the world.
                    camera_drag.cancel();
                    peer_secondary_start.reset();
                }
            }
        }
        const bool panning = overhead() && world_input && active() && right_camera_dragging();
        const auto area = viewport_pixels();
        const point size( std::max( 2, area[2] ), std::max( 2, area[3] ) );
        const point center = size / 2;
        const point cursor = panning && ( pointer.inside || live_pan ) ?
                             point( ( pointer.ndc_x + 1 ) * .5f * size.x,
                                    ( 1 - pointer.ndc_y ) * .5f * size.y ) : center;
        const float seconds = ( now - last_pan ) / 1000.f;
        if( live_pan ) {
            overhead_pan.update_drag( true, panning, cursor, size, seconds );
        } else {
            overhead_pan.update( overhead(), cursor, size, seconds );
        }
        last_pan = now;
        std::optional<tripoint_abs_ms> target;
        std::optional<fp3d_vrm::vec2> drag_look;
        if( panning && pointer.inside && latest_scene && window && !aiming_input &&
            SDL_GetKeyboardFocus() == window ) {
            // Recompute after pan/rotation/zoom even when the mouse stands still.
            const auto floor = fp3d_camera::pointer_floor( camera_pose( now ),
                               static_cast<float>( size.x ) / size.y, pointer.ndc_x, pointer.ndc_y );
            if( floor ) {
                target = latest_scene->origin + tripoint_rel_ms(
                             static_cast<int>( std::floor( ( *floor )[0] + .5f ) ),
                             static_cast<int>( std::floor( ( *floor )[1] + .5f ) ), 0 );
                if( peer_session ) {
                    drag_look = fp3d_vrm::vec2{ ( *floor )[0], ( *floor )[1] };
                } else if( g ) {
                    const auto from_player = latest_scene->origin - get_avatar().pos_abs();
                    drag_look = fp3d_vrm::vec2{ static_cast<float>( from_player.x() ) + ( *floor )[0],
                                               static_cast<float>( from_player.y() ) + ( *floor )[1] };
                }
            }
        }
        if( player_location.observe_drag( panning && !player_motion.death, drag_look, now ) ) {
            player_motion.step.reset();
            if( drag_look ) {
                player_drag_look = drag_look;
            }
        } else {
            player_drag_look.reset();
        }
        if( target != pointer_room ) {
            pointer_room = target;
            if( !peer_session && latest_scene && g && fp3d_snapshot::update_pointer_room(
                    *latest_scene, get_avatar(), get_map(), target ) ) {
                // Camera-only changes must not invalidate the native terrain UI:
                // that calls prepare_view/capture on the entire loaded map.
                latest_scene->render_generation = ++published_generation;
                light_inputs_generation = latest_scene->render_generation;
                pending_gpu_view.reset();
                gpu_world_qa_pending.reset();
            }
        }
    }
    if( requested() && window ) {
        std::string title = std::string( "CDDA 0.I-1 - " ) + ( enabled ? "3D" : "2D" ) +
                            ( modern_2d ? fp3d_ui::text( " / Modern Controls", " / 现代键位" ) : fp3d_ui::text( " / Classic Controls", " / 经典键位" ) ) +
                            fp3d_ui::text( " (F5 / F6: Mode Settings)", " (F5 / F6: 模式设置)" );
        fp3d_ui::append_play_status( title, in_world, peer_session );
        static const bool performance_qa = []() {
            const char *value = std::getenv( "CDDA_FP3D_FRAME_SELFTEST" );
            return value && std::strcmp( value, "1" ) == 0;
        }();
        if( performance_qa ) {
            title = fp3d_ui::text( "Performance Capture (Isolated Copy) - ", "性能采样（独立副本） - " ) + title;
        }
        if( std::strcmp( SDL_GetWindowTitle( window ), title.c_str() ) != 0 ) {
            SDL_SetWindowTitle( window, title.c_str() );
        }
    }
    if( selftest && available && in_world && SDL_GetTicks() >= next_toggle ) {
        if( toggles < 150 ) {
            cycle_mode();
            next_toggle = SDL_GetTicks() + 100;
        } else if( test_step == 0 ) {
            DebugLog( D_INFO, D_MAIN ) << "fp3d: SELFTEST 50 three-mode preset round trips, frames=" << frames;
            // Starting in 3D is the default in the current build; exactly 150
            // transitions return to the initial mode, not necessarily to 2D.
            if( enabled != selftest_initial_3d || modern_2d != selftest_initial_modern ||
                frames == 0 ) {
                disable( "selftest mode or frame invariant failed" );
                return false;
            }
            enabled = true;
            SDL_GetWindowSize( window, &original_width, &original_height );
            SDL_SetWindowSize( window, original_width + 80, original_height + 48 );
            test_step = 1;
            next_toggle = SDL_GetTicks() + 500;
        } else if( test_step == 1 ) {
            int width = 0;
            int height = 0;
            SDL_GetWindowSize( window, &width, &height );
            if( width != original_width + 80 || height != original_height + 48 ) {
                disable( "selftest window resize failed" );
                return false;
            }
            toggle_fullscreen_window(); // The verified 0.I-1 entry point.
            test_step = 2;
            next_toggle = SDL_GetTicks() + 500;
        } else if( test_step == 2 ) {
            if( !( SDL_GetWindowFlags( window ) & SDL_WINDOW_FULLSCREEN ) ) {
                disable( "selftest enter fullscreen failed" );
                return false;
            }
            toggle_fullscreen_window();
            test_step = 3;
            next_toggle = SDL_GetTicks() + 500;
        } else {
            if( SDL_GetWindowFlags( window ) & SDL_WINDOW_FULLSCREEN ) {
                disable( "selftest leave fullscreen failed" );
                return false;
            }
            SDL_SetWindowSize( window, original_width, original_height );
            selftest = false;
            DebugLog( D_INFO, D_MAIN ) << "fp3d: SELFTEST resize/fullscreen round trip complete";
        }
    }
    const auto &submitted = gpu_views.submitted_view();
    const unsigned desired = pickup_source_highlight ? pickup_revision : 0;
    // Keep turn-based 2D moving until the final frame has erased the trail.
    return ( !enabled && !world_projectiles.empty() ) ||
           active() || player_dialogue_view() || player_panel_view() ||
           ( panel_input && turn_based() &&
                         ( submitted ? submitted->pickup_revision : 0 ) != desired );
}

void gpu_world_qa_capture_composite()
{
    if( !gpu_world_qa_composited || !gpu_world_qa_preview ) {
        return;
    }
    const char *path = gpu_world_composite_path();
    if( !path ) {
        return;
    }
    std::unique_ptr<SDL_Surface, decltype( &SDL_DestroySurface )> pixels(
        SDL_RenderReadPixels( renderer, nullptr ), SDL_DestroySurface );
    const bool saved = pixels && SDL_SaveBMP( pixels.get(), path );
    DebugLog( D_INFO, D_MAIN ) << "fp3d: GPU_WORLD_QA composite_saved=" << saved
                              << ", width=" << ( pixels ? pixels->w : 0 )
                              << ", height=" << ( pixels ? pixels->h : 0 );
}

// Native cues compose after both world renderers.
static void draw_npc_speech( const fp3d_camera::pose &camera, const tripoint_abs_ms &origin,
                             const SDL_Rect &clip, float aspect, bool overhead )
{
    if( npc_speech::active().empty() || clip.w <= 0 || clip.h <= 0 ) {
        return;
    }
    const fp3d_camera::frustum view( camera.yaw, camera.pitch, aspect );
    const float scale = get_option<int>( "FP3D_NPC_SCALE" ) / 100.f;
    const float head_height = 1.8f * scale - fp3d_geometry::billboard_lift;
    SDL_Rect old_clip;
    SDL_GetRenderClipRect( renderer, &old_clip );
    const bool clipped = SDL_RenderClipEnabled( renderer );
    SDL_SetRenderClipRect( renderer, &clip );
    for( const auto &speech : npc_speech::active() ) {
        const auto pos = speech.position() - origin;
        const float x = pos.x() + ( overhead ? head_height * view.up_x() : 0.f );
        const float y = pos.z() * fp3d_camera::floor_height +
                        head_height * ( overhead ? view.up_y() : 1.f );
        const float z = pos.y() + ( overhead ? head_height * view.up_z() : 0.f );
        const auto projected = fp3d_camera::project( camera, aspect, x, y, z );
        float screen_x;
        float screen_y;
        if( projected ) {
            screen_x = std::clamp( ( ( *projected )[0] + 1.f ) * .5f, 0.f, 1.f );
            screen_y = std::clamp( ( 1.f - ( *projected )[1] ) * .5f, 0.f, 1.f );
        } else {
            // Keep audible speakers outside the camera frustum at the corresponding edge.
            const float side = ( x - camera.eye.x ) * view.right_x() +
                               ( z - camera.eye.y ) * view.right_z();
            screen_x = side < -.25f ? 0.f : side > .25f ? 1.f : .5f;
            screen_y = screen_x == .5f ? 1.f : .5f;
        }
        draw_npc_speech_bubble( speech.text, point( clip.x + screen_x * clip.w,
                                clip.y + screen_y * clip.h ), clip );
    }
    SDL_SetRenderClipRect( renderer, clipped ? &old_clip : nullptr );
}

static void draw_overhead_sound_markers( const fp3d_camera::pose &camera,
        const tripoint_abs_ms &origin, const SDL_Rect &clip, float aspect,
        const std::vector<sounds::realtime_sound_marker> &markers )
{
    for( const sounds::realtime_sound_marker &marker : markers ) {
        const auto delta = marker.position - origin;
        const auto point_in_view = fp3d_camera::project( camera, aspect, delta.x(), 0.08f, delta.y() );
        if( !point_in_view || std::abs( ( *point_in_view )[0] ) > 1.f ||
            std::abs( ( *point_in_view )[1] ) > 1.f ) {
            continue;
        }
        const point screen( clip.x + ( ( *point_in_view )[0] + 1.f ) * clip.w * .5f,
                            clip.y + ( 1.f - ( *point_in_view )[1] ) * clip.h * .5f );
        draw_realtime_sound_marker( screen, clip, delta.z(), marker.opacity );
    }
}

static void draw_monster_bars( const gpu_view_state &frame, const SDL_FRect &view )
{
    if( !latest_scene || latest_scene->origin != frame.origin || ( !peer_session && !g ) ) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    const fp3d_camera::frustum camera( frame.camera.yaw, frame.camera.pitch, frame.aspect );
    std::vector<Creature *> occupants;
    for( const auto &image : latest_scene->sprites ) {
        if( ( image.kind != fp3d_snapshot::sprite_kind::monster &&
              image.kind != fp3d_snapshot::sprite_kind::character ) ||
            !image.realtime_offset || !image.creature_entity_id ) {
            continue;
        }
        int hp = 0;
        int maximum = 0;
        std::optional<float> action;
        bool windup = false;
        if( peer_session ) {
#if defined(_WIN32)
            const auto *peer = fp3d_multiplayer::peer_view::presented;
            if( !peer || now - peer->creature_time > std::chrono::seconds( 1 ) ) {
                continue;
            }
            const auto it = peer->creatures.find( image.creature_entity_id );
            if( it == peer->creatures.end() || it->second.health <= 0 ||
                !fp3d_multiplayer::draw_creature_in_view( *peer, it->second ) ) {
                continue;
            }
            action = it->second.action_progress;
            windup = it->second.melee_windup;
            if( image.kind == fp3d_snapshot::sprite_kind::monster &&
                peer->show_monster_health( it->second, now ) ) {
                hp = it->second.health;
                maximum = it->second.max_health;
            }
#endif
        } else {
            get_creature_tracker().projected_occupants( image.position, occupants );
            for( const Creature *who : occupants ) {
                if( who->realtime_entity_id() != image.creature_entity_id || who->is_dead_state() ||
                    who->is_avatar() ) {
                    continue;
                }
                action = realtime::creature_progress::get( image.creature_entity_id );
                windup = realtime::creature_progress::winding_up( image.creature_entity_id );
                if( const auto *mon = who->as_monster(); mon && mon->player_hit_bar_until() > now ) {
                    hp = mon->get_hp();
                    maximum = mon->get_hp_max();
                }
                break;
            }
        }
        if( hp <= 0 && !windup ) {
            continue;
        }
        const auto delta = image.position - frame.origin;
        const auto &offset = *image.realtime_offset;
        const float lift = fp3d_geometry::billboard_lift;
        const float rise = image.height * image.display_scale - lift;
        const auto head = fp3d_camera::project( frame.camera, frame.aspect,
                          delta.x() + offset[0] + ( frame.overhead ? camera.up_x() * rise : 0.f ),
                          delta.z() * fp3d_camera::floor_height + image.elevation + lift +
                          ( frame.overhead ? camera.up_y() : 1.f ) * rise,
                          delta.y() + offset[1] + ( frame.overhead ? camera.up_z() * rise : 0.f ) );
        if( head ) {
            const float screen_x = view.x + ( 1.f + ( *head )[0] ) * .5f * view.w;
            const float screen_y = view.y + ( 1.f - ( *head )[1] ) * .5f * view.h;
            const float scale = view.w / ( 2.f * fp3d_camera::horizontal_tangent() * ( *head )[2] );
            fp3d_attack_bar::draw_monster( renderer, view, screen_x, screen_y, scale, hp, maximum );
            if( windup && action ) {
                const auto foot = fp3d_camera::project( frame.camera, frame.aspect,
                                  delta.x() + offset[0], delta.z() * fp3d_camera::floor_height +
                                  image.elevation + lift, delta.y() + offset[1] );
                if( foot ) {
                    fp3d_attack_bar::draw_creature( renderer, view, view.x + ( 1.f + ( *foot )[0] ) * .5f * view.w,
                                           view.y + ( 1.f - ( *foot )[1] ) * .5f * view.h, scale, action, windup );
                }
            }
        }
    }
}

static std::vector<std::uint64_t> projected_teammates;

bool player_on_screen( std::uint64_t entity )
{
    return std::find( projected_teammates.begin(), projected_teammates.end(), entity ) !=
           projected_teammates.end();
}

#if defined(_WIN32)
static void draw_room_names( const fp3d_camera::pose &camera, const tripoint_abs_ms &origin,
                             const SDL_Rect &clip, float aspect, bool overhead )
{
    using namespace fp3d_multiplayer;
    projected_teammates.clear();
    const auto *peer = peer_session ? peer_view::presented : nullptr;
    if( !latest_scene || latest_scene->origin != origin ||
        ( peer_session ? !peer : session_phase() != phase::hosting ) ) {
        return;
    }
    const bool include_self = overhead || third_person_view;
    const fp3d_camera::frustum view( camera.yaw, camera.pitch, aspect );
    std::map<std::uint64_t, std::string> names;
    std::map<std::uint64_t, float> bars;
    if( peer ) {
        for( const auto &actor : peer->players ) {
            names.emplace( actor.id, working_name( actor.nickname, actor.job ) );
            if( actor.id != peer->players.front().id && actor.attack_progress &&
                !( actor.flags & peer_pose::dead ) &&
                std::chrono::steady_clock::now() - peer->pose_time < std::chrono::milliseconds( 450 ) ) {
                bars.emplace( actor.id, *actor.attack_progress );
            }
        }
    } else {
        for( const auto &guest : admission_server::visible_guests() ) {
            if( const auto progress = admission_server::player_progress( *guest.first ) ) {
                bars.emplace( guest.first->realtime_entity_id(), *progress );
            }
            names.emplace( guest.first->realtime_entity_id(),
                           admission_server::player_label( *guest.first, guest.second ) );
        }
    }
    std::vector<player_caption> labels;
    SDL_Color previous;
    SDL_GetRenderDrawColor( renderer, &previous.r, &previous.g, &previous.b, &previous.a );
    for( const auto &image : latest_scene->sprites ) {
        if( image.kind != fp3d_snapshot::sprite_kind::character || !image.realtime_offset ||
            image.position.z() != origin.z() || ( image.is_avatar && !include_self ) ) {
            continue;
        }
        std::string name;
        if( image.is_avatar && !peer ) {
            name = admission_server::player_label( get_avatar(), host_identity().name );
        } else if( const auto it = names.find( image.creature_entity_id ); it != names.end() ) {
            name = it->second;
        }
        const std::string *speech_only = nullptr;
        if( name.empty() && peer ) {
            const auto actor = peer->creatures.find( image.creature_entity_id );
            if( actor != peer->creatures.end() && !actor->second.speech.empty() ) {
                speech_only = &actor->second.speech;
            }
        }
        if( name.empty() && !speech_only ) {
            continue;
        }
        const auto delta = image.position - origin;
        // The overhead renderer leans actor cards towards the camera.
        if( !image.is_avatar && !name.empty() ) {
            const auto center = fp3d_camera::project( camera, aspect,
                                delta.x() + ( *image.realtime_offset )[0],
                                image.elevation + image.height * image.display_scale * 0.5f,
                                delta.y() + ( *image.realtime_offset )[1] );
            if( center && std::abs( ( *center )[0] ) <= 1.f && std::abs( ( *center )[1] ) <= 1.f ) {
                projected_teammates.push_back( image.creature_entity_id );
                if( const auto bar = bars.find( image.creature_entity_id ); bar != bars.end() ) {
                    const auto foot = fp3d_camera::project( camera, aspect,
                                      delta.x() + ( *image.realtime_offset )[0], image.elevation + .02f,
                                      delta.y() + ( *image.realtime_offset )[1] );
                    if( foot ) {
                        const SDL_FRect bounds{ static_cast<float>( clip.x ), static_cast<float>( clip.y ),
                                                static_cast<float>( clip.w ), static_cast<float>( clip.h ) };
                        fp3d_attack_bar::draw( renderer, bounds,
                                               clip.x + ( 1.f + ( *foot )[0] ) * .5f * clip.w,
                                               clip.y + ( 1.f - ( *foot )[1] ) * .5f * clip.h,
                                               clip.h * .082f, bar->second );
                    }
                }
            }
        }
        const float height = image.height * image.display_scale - fp3d_geometry::billboard_lift;
        const float x_head = delta.x() + ( *image.realtime_offset )[0] +
                             ( overhead ? view.up_x() * height : 0.f );
        const float y_head = image.elevation + fp3d_geometry::billboard_lift +
                             ( overhead ? view.up_y() : 1.f ) * height;
        const float z_head = delta.y() + ( *image.realtime_offset )[1] +
                             ( overhead ? view.up_z() * height : 0.f );
        const auto screen = fp3d_camera::project( camera, aspect, x_head, y_head, z_head );
        if( !screen ) {
            continue;
        }
        const int x = clip.x + static_cast<int>( ( 1.f + ( *screen )[0] ) * .5f * clip.w );
        const int y = clip.y + static_cast<int>( ( 1.f - ( *screen )[1] ) * .5f * clip.h );
        if( speech_only ) {
            draw_npc_speech_bubble( *speech_only, point( x, y - 4 ), clip );
            continue;
        }
        labels.push_back( { point( x, y ), std::move( name ),
                            fp3d_multiplayer::chat::bubble( image.creature_entity_id ) } );
    }
    draw_player_captions( labels, clip, true );
    SDL_SetRenderDrawColor( renderer, previous.r, previous.g, previous.b, previous.a );
}
#endif

static void draw_map_overlays( const fp3d_camera::pose &overlay_camera,
                               const tripoint_abs_ms &origin, const SDL_Rect &clip, float aspect )
{
    if( native_map_overlays.empty() || clip.w <= 0 || clip.h <= 0 ) { return; }
    if( overlay_icon_revision != fp3d_materials::revision() ) {
        overlay_icons.clear();
        overlay_icon_revision = fp3d_materials::revision();
    }
    SDL_Rect old_clip;
    SDL_GetRenderClipRect( renderer, &old_clip );
    const bool clipped = SDL_RenderClipEnabled( renderer );
    SDL_SetRenderClipRect( renderer, &clip );
    for( const auto &overlay : native_map_overlays ) {
        const auto offset = overlay.position - origin;
        // Above/below sound art carries its native storey cue; anchor it
        // to the current map plane like 2D, not inside an unseen room.
        const bool sound = overlay.id.compare( 0, 8, "footstep" ) == 0;
        if( overlay.player_feedback ) {
            draw_fp3d_overlay_text( overlay.text,
                                    point( clip.x + clip.w / 2,
                                           clip.y + clip.h * 5 / 8 - overlay.screen_rise ),
                                    overlay.color );
            continue;
        }
        const auto projected = fp3d_camera::project( overlay_camera, aspect, offset.x(),
                               ( sound ? 0 : offset.z() ) * fp3d_camera::floor_height +
                               ( overlay.screen_rise > 0 ? 1.f : .08f ), offset.y() );
        if( !projected ) { continue; }
        const auto &p = *projected;
        const int x = clip.x + static_cast<int>( ( p[0] + 1 ) * .5f * clip.w );
        const int y = clip.y + static_cast<int>( ( 1 - p[1] ) * .5f * clip.h );
        if( !overlay.text.empty() ) {
            draw_fp3d_overlay_text( overlay.text, point( x, y - overlay.screen_rise ), overlay.color );
            continue;
        }
        auto icon = overlay_icons.find( overlay.id );
        if( icon == overlay_icons.end() ) {
            icon = overlay_icons.emplace( overlay.id, fp3d_materials::tileset_icon( overlay.id ) ).first;
        }
        if( !icon->second ) { continue; }
        const int size = static_cast<int>( std::clamp( clip.w /
                         ( 2.f * fp3d_camera::horizontal_tangent() * p[2] ), 12.f, 96.f ) );
        const SDL_Rect dest{ x - size / 2, y - size / 2, size, size };
        RenderTextureRotatedPixels( renderer, icon->second.get(), nullptr, &dest,
                          overlay.rotation < 0 ? 0 : -90.0 * overlay.rotation, nullptr,
                          overlay.rotation < 0 ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE );
    }
    SDL_SetRenderClipRect( renderer, clipped ? &old_clip : nullptr );
}

 // Draw only known vertical transitions on the currently presented storey.
 // Screen-space arrows remain readable at every orbit angle and shader setting.
static void draw_vertical_markers( const fp3d_camera::pose &camera,
                                   const tripoint_abs_ms &origin, const SDL_Rect &clip, float aspect )
{
    if( !latest_scene || latest_scene->origin != origin || clip.w <= 0 || clip.h <= 0 ||
        aiming_input || construction_preview ) {
        return;
    }
    struct vertical_marker {
        tripoint_abs_ms position;
        bool up;
        bool down;
    };
    static std::vector<vertical_marker> markers;
    static std::optional<unsigned> generation;
    static tripoint_abs_ms marker_origin;
    const auto &scene = *latest_scene;
    if( generation != scene.render_generation || marker_origin != origin ) {
        markers.clear();
        generation = scene.render_generation;
        marker_origin = origin;
        for( const auto &tile : scene.cells ) {
            if( tile.position.z() != origin.z() || tile.exterior_only ||
                tile.known != fp3d_snapshot::knowledge::visible ) {
                continue;
            }
            const bool up = tile.goes_up || tile.terrain == "t_gutter_downspout" ||
                            tile.terrain == "t_vitrified_downspout";
            const bool down = tile.goes_down || tile.terrain == "t_gutter_drop" ||
                              tile.terrain == "t_vitrified_gutter_drop";
            if( !( up || down ) ) {
                continue;
            }
            // Do not put an interior marker over an intact opaque roof.
            if( tile.ceiling_present && !tile.glass_ceiling && !tile.cutaway_ceiling &&
                !( scene.camera_cutaway && fp3d_snapshot::cutaway_column( scene, tile ) ) ) {
                continue;
            }
            markers.push_back( { tile.position, up, down } );
        }
    }
    if( markers.empty() ) {
        return;
    }
    SDL_Rect old_clip{};
    SDL_GetRenderClipRect( renderer, &old_clip );
    const bool clipped = SDL_RenderClipEnabled( renderer );
    SDL_BlendMode old_blend = SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode( renderer, &old_blend );
    Uint8 r = 0, g = 0, b = 0, a = 0;
    SDL_GetRenderDrawColor( renderer, &r, &g, &b, &a );
    SDL_SetRenderClipRect( renderer, &clip );
    SDL_SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_BLEND );
    const float bob = .12f * std::sin( static_cast<float>( SDL_GetTicks() % 1600 ) *
                                      ( 6.2831853f / 1600.f ) );
    for( const auto &marker : markers ) {
        const auto d = marker.position - origin;
        const auto projected = fp3d_camera::project( camera, aspect, d.x(), .85f + bob, d.y() );
        if( !projected ) {
            continue;
        }
        const auto &p = *projected;
        const float x = clip.x + ( p[0] + 1.f ) * .5f * clip.w;
        const float y = clip.y + ( 1.f - p[1] ) * .5f * clip.h;
        if( x < clip.x || x >= clip.x + clip.w || y < clip.y || y >= clip.y + clip.h ) {
            continue;
        }
        const float size = std::clamp( clip.w / ( 2.f * fp3d_camera::horizontal_tangent() *
                                       std::max( p[2], .05f ) ) * .28f, 6.f, 16.f );
        const auto arrow = [&]( float cx, bool up ) {
            const float dir = up ? -1.f : 1.f;
            const auto pt = []( float x, float y ) {
                return SDL_Point{ static_cast<int>( std::lround( x ) ),
                                  static_cast<int>( std::lround( y ) ) };
            };
            const std::array<SDL_Point, 3> head{
                pt( cx - size * .55f, y ), pt( cx, y + dir * size * .65f ),
                pt( cx + size * .55f, y )
            };
            const std::array<SDL_Point, 2> stem{
                pt( cx, y + dir * size * .55f ), pt( cx, y - dir * size * .7f )
            };
            // Dark outline under the amber directional glyph, independent of light.
            for( int dx = -1; dx <= 1; ++dx ) {
                for( int dy = -1; dy <= 1; ++dy ) {
                    auto h = head;
                    auto t = stem;
                    for( auto &v : h ) { v.x += dx; v.y += dy; }
                    for( auto &v : t ) { v.x += dx; v.y += dy; }
                    SDL_SetRenderDrawColor( renderer, 18, 16, 12, 230 );
                    RenderLinesPixels( renderer, h.data(), static_cast<int>( h.size() ) );
                    RenderLinesPixels( renderer, t.data(), static_cast<int>( t.size() ) );
                }
            }
            SDL_SetRenderDrawColor( renderer, 245, 194, 68, 255 );
            RenderLinesPixels( renderer, head.data(), static_cast<int>( head.size() ) );
            RenderLinesPixels( renderer, stem.data(), static_cast<int>( stem.size() ) );
        };
        if( marker.up ) { arrow( x - ( marker.down ? size * .75f : 0.f ), true ); }
        if( marker.down ) { arrow( x + ( marker.up ? size * .75f : 0.f ), false ); }
    }
    SDL_SetRenderDrawColor( renderer, r, g, b, a );
    SDL_SetRenderDrawBlendMode( renderer, old_blend );
    SDL_SetRenderClipRect( renderer, clipped ? &old_clip : nullptr );
}
// ---------------------------------------------------------------- aiming HUD
// World-space aiming markers for the overhead view. Everything here is closed
// except for one point and one stroke: the current aim tile gets four corner
// brackets and a thin ground ring, and a dim dashed line of fire connects the
// avatar to it. Positions come from the same camera projection the world render
// uses, so the markers follow camera movement, orbit and zoom exactly, and the
// hit resolution of the native targeting code is never touched.
namespace
{
inline SDL_Color aim_accent()
{
    // #E5B940
    return SDL_Color{ 0xE5, 0xB9, 0x40, 0xFF };
}
inline SDL_Color aim_muted()
{
    // #9FA6AD
    return SDL_Color{ 0x9F, 0xA6, 0xAD, 0xFF };
}

void aim_stroke( const std::vector<SDL_Point> &points, const SDL_Color &color, Uint8 alpha )
{
    if( points.size() < 2 ) {
        return;
    }
    SDL_SetRenderDrawColor( renderer, color.r, color.g, color.b, alpha );
    RenderLinesPixels( renderer, points.data(), static_cast<int>( points.size() ) );
}

// One corner bracket: two short strokes meeting at the corner.
void aim_bracket( float x, float y, float horizontal, float vertical, float arm,
                  const SDL_Color &color, Uint8 alpha )
{
    aim_stroke( { { static_cast<int>( std::lround( x ) ), static_cast<int>( std::lround( y ) ) },
        { static_cast<int>( std::lround( x + horizontal * arm ) ), static_cast<int>( std::lround( y ) ) } },
    color, alpha );
    aim_stroke( { { static_cast<int>( std::lround( x ) ), static_cast<int>( std::lround( y ) ) },
        { static_cast<int>( std::lround( x ) ), static_cast<int>( std::lround( y + vertical * arm ) ) } },
    color, alpha );
}

// Thin ground ring: a flattened ellipse so it reads as lying on the floor
// instead of as a second reticle.
void aim_ground_ring( float cx, float cy, float radius, float squash,
                      const SDL_Color &color, Uint8 alpha )
{
    constexpr int segments = 28;
    std::vector<SDL_Point> points;
    points.reserve( segments + 1 );
    for( int i = 0; i <= segments; ++i ) {
        const float angle = 2.f * 3.14159265358979323846f * static_cast<float>( i ) / segments;
        points.push_back( { static_cast<int>( std::lround( cx + std::cos( angle ) * radius ) ),
                            static_cast<int>( std::lround( cy + std::sin( angle ) * radius * squash ) ) } );
    }
    aim_stroke( points, color, alpha );
}
}

static void draw_aiming_markers( const fp3d_camera::pose &camera, const tripoint_abs_ms &origin,
                                 const SDL_Rect &clip, float aspect )
{
    if( !aimed_tile || clip.w <= 0 || clip.h <= 0 ) {
        return;
    }
    struct screen_point {
        float x = 0.f;
        float y = 0.f;
        float tile = 0.f;
    };
    const auto project = [&]( const tripoint_abs_ms &position, float height,
    screen_point & out ) {
        const auto offset = position - origin;
        const auto projected = fp3d_camera::project( camera, aspect, offset.x(), height, offset.y() );
        if( !projected ) {
            return false;
        }
        const auto &p = *projected;
        out.x = clip.x + ( p[0] + 1.f ) * .5f * clip.w;
        out.y = clip.y + ( 1.f - p[1] ) * .5f * clip.h;
        out.tile = clip.w / ( 2.f * fp3d_camera::horizontal_tangent() * std::max( p[2], .05f ) );
        // Reject markers whose anchor sits well outside the 3D viewport; the
        // clip rect alone would still let a long stroke smear along an edge.
        const float margin = std::max( out.tile, 4.f ) * 3.f;
        return out.x > clip.x - margin && out.x < clip.x + clip.w + margin &&
               out.y > clip.y - margin && out.y < clip.y + clip.h + margin;
    };

    screen_point target;
    if( !project( *aimed_tile, .05f, target ) ) {
        return;
    }
    screen_point source;
    const bool has_source = project( origin, .05f, source );

    SDL_BlendMode previous_blend = SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode( renderer, &previous_blend );
    Uint8 r = 0;
    Uint8 g = 0;
    Uint8 b = 0;
    Uint8 a = 0;
    SDL_GetRenderDrawColor( renderer, &r, &g, &b, &a );
    SDL_Rect clip_before{};
    SDL_GetRenderClipRect( renderer, &clip_before );    const bool was_clipped = SDL_RenderClipEnabled( renderer );
    SDL_SetRenderClipRect( renderer, &clip );
    SDL_SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_BLEND );

    const float tile = std::max( target.tile, 6.f );

    // Line of fire: dim, dashed and thin, so it never competes with the world.
    if( has_source && ( std::fabs( source.x - target.x ) > 1.f ||
                        std::fabs( source.y - target.y ) > 1.f ) ) {
        const float dx = target.x - source.x;
        const float dy = target.y - source.y;
        const float length = std::hypot( dx, dy );
        const float dash = std::max( 4.f, tile * .22f );
        const float nx = dx / length;
        const float ny = dy / length;
        for( float run = 0.f; run < length; run += dash * 2.f ) {
            const float end = std::min( run + dash, length );
            aim_stroke( { { static_cast<int>( std::lround( source.x + nx * run ) ),
                    static_cast<int>( std::lround( source.y + ny * run ) ) },
                { static_cast<int>( std::lround( source.x + nx * end ) ),
                    static_cast<int>( std::lround( source.y + ny * end ) ) } },
            aim_accent(), 105 );
        }
    }

    // Weak highlight for the tile under the mouse when it differs from the aim
    // tile (keyboard aiming), never a second full lock frame.
    if( const auto hovered = pointer_tile(); hovered && *hovered != *aimed_tile ) {
        screen_point hover;
        if( project( *hovered, .05f, hover ) ) {
            const float half = std::max( hover.tile, 6.f ) * .42f;
            aim_bracket( hover.x - half, hover.y - half, 1.f, 1.f, half * .45f, aim_muted(), 70 );
            aim_bracket( hover.x + half, hover.y - half, -1.f, 1.f, half * .45f, aim_muted(), 70 );
            aim_bracket( hover.x - half, hover.y + half, 1.f, -1.f, half * .45f, aim_muted(), 70 );
            aim_bracket( hover.x + half, hover.y + half, -1.f, -1.f, half * .45f, aim_muted(), 70 );
        }
    }

    // Current target: four corner brackets plus a thin ring at its feet. Only
    // the aimed tile is marked, so no field of large frames appears.
    const bool creature = aimed_creature && *aimed_creature == *aimed_tile;
    const float half = tile * ( creature ? .62f : .5f );
    const float arm = half * ( creature ? .55f : .4f );
    const Uint8 alpha = creature ? 235 : 150;
    aim_bracket( target.x - half, target.y - half, 1.f, 1.f, arm, aim_accent(), alpha );
    aim_bracket( target.x + half, target.y - half, -1.f, 1.f, arm, aim_accent(), alpha );
    aim_bracket( target.x - half, target.y + half, 1.f, -1.f, arm, aim_accent(), alpha );
    aim_bracket( target.x + half, target.y + half, -1.f, -1.f, arm, aim_accent(), alpha );
    if( creature ) {
        aim_ground_ring( target.x, target.y + tile * .1f, tile * .52f, .34f, aim_accent(), 150 );
    } else {
        aim_ground_ring( target.x, target.y + tile * .1f, tile * .38f, .32f, aim_muted(), 90 );
    }

    SDL_SetRenderClipRect( renderer, was_clipped ? &clip_before : nullptr );
    SDL_SetRenderDrawBlendMode( renderer, previous_blend );
    SDL_SetRenderDrawColor( renderer, r, g, b, a );
}

static void draw_throw_preview( const gpu_view_state &frame )
{
    Uint8 r, g, b, a;
    SDL_GetRenderDrawColor( renderer, &r, &g, &b, &a );
    if( modern_throw::preview_range > 0 && !overhead_view ) {
        const auto end = firing_target( modern_throw::preview_range );
        if( end && end->z() == frame.origin.z() ) {
            const float dx = end->x() - frame.origin.x();
            const float dy = end->y() - frame.origin.y();
            // Solve the vertical launch speed for a landing at the camera pick.
            const float distance = std::hypot( dx, dy );
            SDL_SetRenderDrawColor( renderer, 255, 201, 73, 255 );
            std::optional<std::pair<int, int>> previous;
            for( int i = 0; i <= 48; ++i ) {
                const float t = i / 48.f;
                const float h = modern_throw::height( distance, t );
                const auto pt = project_world( frame.origin.x() + .5 + dx * t,
                                frame.origin.y() + .5 + dy * t, frame.origin.z(), h );
                if( previous && pt && i % 3 ) {
                    SDL_RenderLine( renderer, previous->first, previous->second, pt->first, pt->second );
                }
                previous = pt;
            }
            if( previous ) {
                const SDL_FRect mark{ previous->first - 4.f, previous->second - 4.f, 8.f, 8.f };
                SDL_RenderRect( renderer, &mark );
            }
        }
    }
    SDL_SetRenderDrawColor( renderer, r, g, b, a );
}

static void draw_gpu_hand_and_reticle( const SDL_FRect &view, const gpu_view_state &frame,
                                       bool hand_in_world )
{
    if( frame.overhead || visual_overhead() || !latest_scene ) {
        return;
    }
    const float strike = held_item_strike( SDL_GetTicks() );
    if( !third_person_view && !( transition_third && camera_transition.active( SDL_GetTicks() ) ) &&
        !hand_in_world && latest_scene->held_item ) {
        const auto uv = fp3d_materials::lookup_gpu(
                            fp3d_materials::sprite_key( *latest_scene->held_item ) );
        auto *atlas = fp3d_materials::gpu_colour_atlas( renderer );
        float w = 0;
        float h = 0;
        if( uv && atlas && SDL_GetTextureSize( atlas, &w, &h ) ) {
            const SDL_FRect source{ uv->left * w, uv->top * h,
                                   ( uv->right - uv->left ) * w, ( uv->bottom - uv->top ) * h };
            const bool thrust = modern_reach::active() || ( thrust_swing && strike > 0.f );
            SDL_FRect dest = fp3d_gpu_world_qa::hand_sprite_rect( view.w, view.h, strike, thrust );
            dest.x += view.x;
            dest.y += view.y;
            SDL_BlendMode previous = SDL_BLENDMODE_NONE;
            SDL_GetTextureBlendMode( atlas, &previous );
            SDL_SetTextureBlendMode( atlas, SDL_BLENDMODE_BLEND );
            const SDL_Rect clip{ static_cast<int>( view.x ), static_cast<int>( view.y ),
                                 static_cast<int>( view.w ), static_cast<int>( view.h ) };
            SDL_Rect previous_clip{};
            SDL_GetRenderClipRect( renderer, &previous_clip );
            const bool clipped = SDL_RenderClipEnabled( renderer );
            SDL_SetRenderClipRect( renderer, &clip );
            SDL_RenderTextureRotated( renderer, atlas, &source, &dest,
                                      fp3d_gpu_world_qa::hand_sprite_angle( strike, thrust ), nullptr, SDL_FLIP_HORIZONTAL );
            SDL_SetRenderClipRect( renderer, clipped ? &previous_clip : nullptr );
            SDL_SetTextureBlendMode( atlas, previous );
        }
    }
    Uint8 r, g, b, a;
    SDL_GetRenderDrawColor( renderer, &r, &g, &b, &a );
    const float x = view.x + view.w / 2;
    const float y = view.y + view.h / 2;
    const auto now = SDL_GetTicks();
    fp3d_hit_marker::begin_frame( true, now );
    if( fp3d_hit_marker::opacity( now ) > 0.f ) {
        fp3d_hit_marker::draw( renderer, view, x, y, now );
    } else if( modern_reach::active() ) {
        fp3d_aim_reticle::draw( renderer, view, 1.f );
    } else if( realtime_aim_steadiness ) {
        fp3d_aim_reticle::draw( renderer, view, realtime_aim_steadiness );
    } else if( aiming::reticle() ) {
        if( !reticle_aim_menu ) {
            fp3d_aim_reticle::draw( renderer, view, reticle_steadiness );
        }
    } else if( !aiming_input && !overhead_view &&
        frame.geometry_generation == latest_scene->geometry_generation &&
        interaction_available( interaction_target( frame.camera, frame.aspect, frame.pointer_reach, frame.structure_opacity ) ) ) {
        SDL_SetRenderDrawColor( renderer, 255, 191, 77, 255 );
        const float size = view.h * .009f;
        const SDL_FPoint lines[] = { { x, y + size }, { x + size, y }, { x, y - size },
                                    { x - size, y }, { x, y + size } };
        SDL_RenderLines( renderer, lines, 5 );
    } else {
        SDL_SetRenderDrawColor( renderer, 204, 204, 204, 255 );
        const float size = view.h * .006f;
        SDL_RenderLine( renderer, x - size, y, x + size, y );
        SDL_RenderLine( renderer, x, y - size, x, y + size );
    }
    SDL_SetRenderDrawColor( renderer, r, g, b, a );
}

static bool iris_city_open_sky( const map &here, const tripoint_bub_ms &site )
{
    if( site.z() < 0 || !here.is_outside( site ) ) {
        return false;
    }
    for( const auto &column : closest_points_first( site, 1 ) ) {
        for( int dz = 1; dz <= fp3d_snapshot::render_above; ++dz ) {
            const auto roof = column + tripoint_rel_ms( 0, 0, dz );
            if( here.inbounds( roof ) && here.has_floor_or_support( roof ) ) {
                return false;
            }
        }
    }
    return true;
}

static void queue_iris_city_step( SDL_Keycode key = SDLK_W, SDL_Scancode scan = SDL_SCANCODE_W )
{
    SDL_Event step{};
    step.type = SDL_EVENT_KEY_DOWN;
    step.key.windowID = SDL_GetWindowID( window );
    step.key.key = key;
    step.key.scancode = scan;
    step.key.down = true;
    SDL_PushEvent( &step );
    step.type = SDL_EVENT_KEY_UP;
    step.key.down = false;
    SDL_PushEvent( &step );
}

static void sample_player_frames( const gpu_view_state &frame )
{
    static const char *const path = std::getenv( "CDDA_FP3D_PLAYER_FRAME_QA" );
    static const bool motion = std::getenv( "CDDA_FP3D_PLAYER_QA_FRAME_MOTION" ) != nullptr;
    static const bool pose_detail = std::getenv( "CDDA_FP3D_PLAYER_QA_POSE_DETAIL" ) != nullptr;
    if( !path || !frame.overhead ) {
        return;
    }
    struct capture {
        std::ofstream csv;
        Uint64 began = 0;
        Uint64 previous = 0;
        std::uint64_t submission = 0;
        unsigned steps = 0;
        float azimuth = 0;
        bool finished = false;
    };
    static capture run;
    if( run.finished || frame.submission == run.submission ) {
        return;
    }
    const bool iris = gpu_live_world->showing_iris();
    const auto stamp = gpu_live_world->player_frame_stamp();
    if( iris != ( fp3d_shaderpacks::selected() != "off" ) ||
        ( !get_option<std::string>( "FP3D_PLAYER_VRM" ).empty() && stamp.instance == 0 ) ) {
        return;
    }
    run.submission = frame.submission;
    const auto now = SDL_GetTicksNS();
    if( !run.began ) {
        run.began = now;
        run.azimuth = orbit_camera.azimuth;
        if( motion ) {
            orbit_camera.distance = 2.0f;
            orbit_camera.elevation = 10.0f;
        } else if( pose_detail ) {
            orbit_camera.distance = 4.f;
        }
        return;
    }
    constexpr Uint64 settle = 3'000'000'000;
    constexpr Uint64 duration = 20'000'000'000;
    if( now - run.began < settle ) {
        return;
    }
    if( now - run.began >= settle + duration ) {
        run.csv.close();
        run.finished = true;
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: player frame sample complete" );
        return;
    }
    if( !run.previous ) {
        run.csv.open( std::filesystem::u8path( path ) );
        if( !run.csv ) {
            run.finished = true;
            return;
        }
        run.csv << "elapsed_ms,interval_ms,iris,instance,poses,focused,width,height";
        if( motion ) {
            run.csv << ",phase,player_x,player_y,camera_yaw";
            auto screenshot = std::filesystem::u8path( path );
            screenshot.replace_extension( ".bmp" );
            const SDL_Surface_Ptr pixels( SDL_RenderReadPixels( renderer, nullptr ) );
            if( !pixels || !SDL_SaveBMP( pixels.get(), screenshot.u8string().c_str() ) ) {
                SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Player frame sample screenshot: %s", SDL_GetError() );
            }
        } else if( pose_detail ) {
            run.csv << ",camera_distance,iris_geometry_builds,iris_geometry_reuses,full_triangles,view_triangles";
        }
        run.csv << '\n';
    } else {
        const double elapsed = ( now - run.began - settle ) / 1e9;
        run.csv << ( now - run.began - settle ) / 1e6 << ',' << ( now - run.previous ) / 1e6 << ',' <<
                iris << ',' << stamp.instance << ',' << stamp.poses << ',' <<
                ( SDL_GetKeyboardFocus() == window ) << ',' << texture_width << ',' << texture_height;
        if( motion ) {
            const auto position = get_avatar().pos_abs();
            run.csv << ',' << ( elapsed < 10.0 ? "orbit" : "walk" ) << ',' <<
                    position.x() << ',' << position.y() << ',' << frame.camera.yaw;
            if( elapsed < 10.0 ) {
                orbit_camera.azimuth = run.azimuth + 35.f * std::sin( elapsed * 1.8 );
            } else {
                orbit_camera.azimuth = run.azimuth;
                if( world_input && elapsed >= 10.2 + run.steps * .55 ) {
                    if( run.steps % 2 == 0 ) {
                        queue_iris_city_step();
                    } else {
                        queue_iris_city_step( SDLK_S, SDL_SCANCODE_S );
                    }
                    ++run.steps;
                }
            }
        } else if( pose_detail ) {
            orbit_camera.distance = elapsed >= 6.0 && elapsed < 14.0 ?
                                    fp3d_camera::orbit_max_distance : 4.f;
            const auto &eye = frame.camera.eye;
            run.csv << ',' << std::hypot( eye.x, eye.height, eye.y ) << ',' <<
                    stamp.iris_geometry_builds << ',' << stamp.iris_geometry_reuses << ',' <<
                    stamp.full_triangles << ',' << stamp.view_triangles;
        }
        run.csv << '\n';
    }
    run.previous = now;
}

static void capture_player_switch_qa( const gpu_view_state &frame )
{
    static const char *const path = std::getenv( "CDDA_FP3D_PLAYER_SWITCH_QA" );
    if( !path || !frame.overhead || !fp3d_regression::iris_feature_qa_directory() || !world_input ) {
        return;
    }
    enum source : unsigned { tiles, pmx, vrm };
    struct step {
        source target;
        Uint64 settle_ms;
        bool cancel = false;
    };
    constexpr std::array<const char *, 3> choices{ "", "大肥鱼/大肥鱼.pmx", "DeepSeek.vrm" };
    constexpr std::array<const char *, 3> labels{ "tiles", "pmx", "vrm" };
    constexpr std::array<step, 3> warmup{ { { tiles, 1500 }, { pmx, 500 }, { vrm, 500 } } };
    constexpr std::array<step, 6> cycle{ {
            { tiles, 350 }, { pmx, 500 }, { vrm, 160, true },
            { tiles, 350 }, { pmx, 500 }, { vrm, 500 }
        }
    };
    static const unsigned cycles = std::getenv( "CDDA_FP3D_PLAYER_SWITCH_SOAK" ) ? 72 : 6;
    const std::size_t last = warmup.size() + cycles * cycle.size();
    struct capture {
        std::ofstream csv;
        std::size_t index = 0;
        std::uint64_t submission = 0;
        Uint64 started = 0;
        Uint64 previous_frame = 0;
        Uint64 requested = 0;
        Uint64 matched = 0;
        std::optional<tripoint_abs_ms> origin;
        int moves = 0;
        int turn = 0;
        source previous = tiles;
        std::array<std::string, 3> fingerprints;
        bool finished = false;
    };
    static capture run;
    if( run.finished || frame.submission == run.submission ) {
        return;
    }
    const auto &avatar = get_avatar();
    const int turn = to_turn<int>( calendar::turn );
    const auto now = SDL_GetTicksNS();
    if( !run.origin ) {
        run.origin = avatar.pos_abs();
        run.moves = avatar.get_moves();
        run.turn = turn;
        run.started = now;
        run.csv.open( std::filesystem::u8path( path ) );
        if( run.csv ) {
            run.csv << "elapsed_ms,interval_ms,step,target,visible,instance,poses,focused\n";
        }
    }
    const auto stop = [&]( const char *result, const char *reason ) {
        run.finished = true;
        run.csv.close();
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: player switch QA result=%s step=%u reason=%s",
                     result, static_cast<unsigned>( run.index ), reason );
    };
    if( !run.csv || avatar.pos_abs() != *run.origin || avatar.get_moves() != run.moves || turn != run.turn ) {
        stop( "failed", "capture unavailable or avatar moved" );
        return;
    }
    const auto *model = gpu_live_world->player_resource();
    const auto visible = model ? ( model->pmx ? pmx : vrm ) : tiles;
    const auto stamp = gpu_live_world->player_frame_stamp();
    run.submission = frame.submission;
    auto next = run.index < warmup.size() ? warmup[run.index] :
                run.index < last ? cycle[( run.index - warmup.size() ) % cycle.size()] : step{ tiles, 12000 };
    if( next.cancel && ( run.index - warmup.size() ) / cycle.size() % 2 != 0 ) {
        // Alternate between canceling the CPU request and a model already uploading.
        next.settle_ms = 1250;
    }
    if( !run.requested ) {
        run.previous = visible;
        get_options().get_option( "FP3D_PLAYER_VRM" ).setValue( choices[next.target] );
        run.requested = now;
        run.matched = 0;
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: player switch QA request step=%u target=%s cancel=%d",
                     static_cast<unsigned>( run.index ), labels[next.target], next.cancel );
    }
    if( run.previous_frame ) {
        run.csv << ( now - run.started ) / 1e6 << ',' << ( now - run.previous_frame ) / 1e6 << ','
                << run.index << ',' << labels[next.target] << ',' << labels[visible] << ','
                << stamp.instance << ',' << stamp.poses << ',' << ( SDL_GetKeyboardFocus() == window ) << '\n';
    }
    run.previous_frame = now;
    const bool ready = visible == next.target && ( visible == tiles ? stamp.instance == 0 : stamp.instance != 0 );
    if( ( visible != run.previous && visible != next.target ) || ( run.matched && !ready ) ) {
        stop( "failed", "a superseded model became active" );
        return;
    }
    if( ready && !run.matched ) {
        if( model ) {
            auto &expected = run.fingerprints[visible];
            if( !expected.empty() && expected != model->content_hash ) {
                stop( "failed", "model identity changed on return" );
                return;
            }
            expected = model->content_hash;
        }
        run.matched = now;
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: player switch QA ready step=%u target=%s ms=%.3f",
                     static_cast<unsigned>( run.index ), labels[visible], ( now - run.requested ) / 1e6 );
        run.csv.flush();
    }
    constexpr Uint64 timeout = 20'000'000'000;
    if( !run.matched && now - run.requested >= timeout ) {
        stop( "failed", "model selection timed out" );
    } else if( ( next.cancel || run.matched ) &&
               now - ( next.cancel ? run.requested : run.matched ) >= next.settle_ms * 1'000'000 ) {
        if( run.index == last ) {
            stop( "passed", "all selections settled with the avatar stationary" );
        } else {
            ++run.index;
            run.requested = 0;
        }
    }
}

static void capture_iris_feature_qa( const gpu_view_state &frame )
{
    const auto *directory = fp3d_regression::iris_feature_qa_directory();
    if( !directory || !latest_scene || latest_scene->render_generation != frame.render_generation ||
        env_enabled( "CDDA_FP3D_VRM_QA_WATER_EDGE" ) || std::getenv( "CDDA_FP3D_VRM_QA_DEPTH" ) ) {
        return;
    }
    if( const char *case_name = std::getenv( "CDDA_FP3D_IRIS_RECEIVER_QA" ) ) {
        // The feature fixture validated the case name and isolated world
        // before publishing the scene. Keep shutter, weather and viewpoint
        // fixed for paired native/pack captures; no injected input or focus.
        static unsigned stable_frames = 0;
        static std::uint64_t previous_submission = 0;
        static bool saved = false;
        if( saved ) {
            return;
        }
        const bool tower = std::string_view( case_name ) == "tower";
        const bool native = env_enabled( "CDDA_FP3D_IRIS_RECEIVER_QA_NATIVE" );
        yaw = 0.f;
        pitch = tower ? -39.f : 0.f;
        if( frame.overhead || std::abs( frame.camera.yaw - yaw ) > .05f ||
            std::abs( frame.camera.pitch - pitch ) > .05f ||
            gpu_live_world->showing_iris() == native ) {
            stable_frames = 0;
            if( g ) {
                g->invalidate_main_ui_adaptor();
            }
            return;
        }
        if( frame.submission != previous_submission ) {
            previous_submission = frame.submission;
            ++stable_frames;
        }
        if( stable_frames < 45 ) {
            if( g ) {
                g->invalidate_main_ui_adaptor();
            }
            return;
        }
        const std::string filename = std::string( directory ) + "/receiver.bmp";
        std::unique_ptr<SDL_Surface, decltype( &SDL_DestroySurface )> pixels(
            SDL_RenderReadPixels( renderer, nullptr ), SDL_DestroySurface );
        if( !pixels || !SDL_SaveBMP( pixels.get(), filename.c_str() ) ) {
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris receiver capture failed: %s", SDL_GetError() );
            saved = true;
            return;
        }
        const auto result = std::filesystem::u8path( directory ) / "receiver-result.txt";
        std::ofstream report( result );
        report << "case=" << case_name << '\n' << "mode=" << ( native ? "native" : "iris" )
               << '\n' << "z=" << frame.origin.z() << '\n'
               << "yaw=" << frame.camera.yaw << '\n' << "pitch=" << frame.camera.pitch << '\n'
               << "bitmap=" << pixels->w << 'x' << pixels->h << '\n'
               << "revision=" << gpu_live_world->iris_frame_revision() << '\n';
        if( report ) {
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris receiver QA capture complete: %s", case_name );
        }
        saved = true;
        return;
    }
    enum class phase { lit, dark, walk, climb, overhead, native, done };
    static phase stage = phase::lit;
    static std::optional<tripoint_abs_ms> origin;
    static Uint64 started = 0;
    static Uint64 time_of_frame = 0;
    static std::uint64_t submission = 0;
    static std::ofstream timing;
    const auto fail = []( const char *reason ) {
        SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris feature QA failed: %s", reason );
        stage = phase::done;
    };
    if( stage == phase::done ) {
        return;
    }
    const bool iris_frame = gpu_live_world->showing_iris();
    if( iris_frame == ( stage == phase::native ) ) {
        return;
    }
    const Uint64 now = SDL_GetTicksNS();
    if( !origin ) {
        origin = frame.origin;
        timing.open( std::filesystem::u8path( directory ) / "frames.csv" );
        timing << "phase,submission,interval_ms,turn,z,yaw,width,height\n";
        if( !timing ) {
            fail( "could not write timing results" );
            return;
        }
        SDL_RaiseWindow( window );
    }
    if( !started ) {
        started = now;
        time_of_frame = 0;
    }
    const auto turn = to_turn<int>( calendar::turn );
    if( frame.submission != submission ) {
        submission = frame.submission;
        if( time_of_frame ) {
            timing << static_cast<int>( stage ) << ',' << frame.submission << ',' <<
                   ( now - time_of_frame ) / 1e6 << ',' << turn << ',' << frame.origin.z() << ',' <<
                   frame.camera.yaw << ',' << texture_width << ',' << texture_height << '\n';
        }
        time_of_frame = now;
    }
    const Uint64 elapsed = now - started;
    const auto stairs = *origin + tripoint_rel_ms( 0, -1, 0 );
    if( stage == phase::walk ) {
        if( frame.origin == stairs ) {
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris feature QA native walk, turn=%d", turn );
            queue_iris_city_step( SDLK_PAGEUP, SDL_SCANCODE_PAGEUP );
            stage = phase::climb;
            started = 0;
        } else if( elapsed > 8000000000ULL ) {
            fail( "native walk to stairs stalled" );
        }
        return;
    }
    if( stage == phase::climb && frame.origin.z() != origin->z() + 1 ) {
        if( elapsed > 8000000000ULL ) {
            fail( "native stair climb stalled" );
        }
        return;
    }
    if( ( stage == phase::overhead || stage == phase::native ) && !frame.overhead ) {
        return;
    }
    if( !frame.overhead ) {
        // Keep moving the camera during the timing interval. Settle back to
        // the same pose for the lit/unlit A/B captures and the native walk.
        yaw = elapsed < 2200000000ULL ? 16.f * std::sin( elapsed / 4e8 ) : 0.f;
        pitch = -12.f;
    }
    if( elapsed < 3000000000ULL || ( !frame.overhead &&
                                     ( std::abs( frame.camera.yaw ) > .01f ||
                                       std::abs( frame.camera.pitch - pitch ) > .01f ) ) ) {
        return;
    }
    const auto lights = std::count_if( latest_scene->lights.begin(), latest_scene->lights.end(),
    []( const auto &light ) { return light.source == "t_utility_light"; } );
    const auto &stats = frame.iris_feature;
    const bool require_pbr = !env_enabled( "CDDA_FP3D_HORIZONS_QA_OPTIONAL_PBR" );
    if( stage == phase::lit && ( lights <= 8 || !stats.vehicle_batches || !stats.furniture ||
                                 ( require_pbr && !stats.auxiliary_tiles ) || !stats.wheels ) ) {
        SDL_LogWarn( SDL_LOG_CATEGORY_RENDER,
                     "Iris feature QA failed: incomplete fixture (lights=%d, vehicle=%u, furniture=%u, wheels=%u, PBR=%u)",
                     static_cast<int>( lights ), stats.vehicle_batches, stats.furniture, stats.wheels, stats.auxiliary_tiles );
        stage = phase::done;
        return;
    }
    if( stage == phase::dark && lights != 0 ) {
        if( elapsed > 8000000000ULL ) {
            fail( "extinguished lights remained in the snapshot" );
        }
        return;
    }
    const char *name = stage == phase::lit ? "lit" : stage == phase::dark ? "dark" :
                       stage == phase::climb ? "upper" : stage == phase::overhead ? "overhead" : "native";
    const std::string path = std::string( directory ) + "/" + name + ".bmp";
    std::unique_ptr<SDL_Surface, decltype( &SDL_DestroySurface )> pixels(
        SDL_RenderReadPixels( renderer, nullptr ), SDL_DestroySurface );
    if( !pixels || !SDL_SaveBMP( pixels.get(), path.c_str() ) ) {
        fail( SDL_GetError() );
        return;
    }
    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER,
                 "Iris feature QA %s: turn=%d z=%d sources=%d block_cells=%u vehicle_batches=%u wheels=%u furniture=%u aux_tiles=%u revision=%llu",
                 name, turn, frame.origin.z(), static_cast<int>( lights ), stats.light_cells, stats.vehicle_batches,
                 stats.wheels, stats.furniture, stats.auxiliary_tiles,
                 static_cast<unsigned long long>( gpu_live_world->iris_frame_revision() ) );
    started = 0;
    switch( stage ) {
        case phase::lit:
            stage = phase::dark;
            fp3d_regression::iris_feature_qa_disable_lights();
            break;
        case phase::dark:
            stage = phase::walk;
            queue_iris_city_step();
            break;
        case phase::climb:
            stage = phase::overhead;
            toggle_camera();
            break;
        case phase::overhead:
            stage = phase::native;
            if( !fp3d_shaderpacks::choose( "off" ) ) {
                fail( "could not switch to native GPU rendering" );
            }
            break;
        case phase::native:
            timing.close();
            stage = phase::done;
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris feature QA complete" );
            break;
        default:
            break;
    }
}

static void benchmark_iris_city_qa( const gpu_view_state &frame, const char *directory,
                                    bool compare_horizons = false )
{
    struct benchmark {
        std::optional<tripoint_abs_ms> site;
        std::vector<tripoint_abs_ms> route;
        size_t step = 0;
        Uint64 step_deadline = 0;
        unsigned mode = 0;
        bool finished = false;
        std::optional<std::uint64_t> revision;
        Uint64 warmup_end = 0;
        Uint64 started = 0;
        Uint64 previous_sample = 0;
        std::uint64_t previous_submission = 0;
        bool trace_armed = false;
        unsigned captures = 0;
        std::ofstream csv;
        unsigned camera_check = 0;
        Uint64 camera_check_at = 0;
    };
    static benchmark run;
    static const bool trace = env_enabled( "CDDA_FP3D_IRIS_CITY_TRACE" );
    if( run.finished || !g || !latest_scene ) {
        return;
    }
    const auto fail = []( const char *reason ) {
        SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris city QA capture failed: %s", reason );
        run.finished = true;
    };
    const auto mode_names = compare_horizons ?
                            std::array<const char *, 3>{ "legacy", "off", "advanced" } :
                            std::array<const char *, 3>{ "authored", "full-sampling", "off" };
    if( compare_horizons && run.mode == mode_names.size() ) {
        constexpr std::array<const char *, 3> names{ "overhead", "third-person", "first-person-return" };
        const auto step = run.camera_check;
        const auto now = SDL_GetTicks();
        if( !run.camera_check_at ) {
            toggle_camera();
            if( step == 0 ) {
                orbit_camera.distance = fp3d_camera::orbit_max_distance;
                orbit_camera.azimuth = 31.f;
                orbit_camera.elevation = 34.f;
            }
            run.camera_check_at = now + 1400;
            return;
        }
        if( now < run.camera_check_at || frame.camera_transition || frame.overhead != ( step == 0 ) ) {
            return;
        }
        const std::string file = std::string( directory ) + "/advanced-" + names[step] + ".bmp";
        std::unique_ptr<SDL_Surface, decltype( &SDL_DestroySurface )> pixels(
            SDL_RenderReadPixels( renderer, nullptr ), SDL_DestroySurface );
        if( !pixels || !SDL_SaveBMP( pixels.get(), file.c_str() ) ) {
            fail( SDL_GetError() );
            return;
        }
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Horizons camera QA captured %s, batches=%u",
                     names[step], gpu_live_world->horizons_draws().batches );
        run.camera_check_at = 0;
        if( ++run.camera_check == names.size() ) {
            run.finished = true;
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris city QA benchmark complete" );
        }
        return;
    }
    const auto &here = get_map();
    auto &you = get_avatar();
    if( !run.site ) {
        if( compare_horizons ) {
            you.clear_destination();
        }
        const auto position = you.pos_bub( here );
        for( const auto &site : closest_points_first( position, 10 ) ) {
            if( !here.inbounds( site ) || !here.passable( site ) || !iris_city_open_sky( here, site ) ) {
                continue;
            }
            if( site != position ) {
                const auto route = g->safe_route_to( you, site, 0, []( const std::string & ) {} );
                if( !route || route->empty() || route->back() != site ) {
                    continue;
                }
                for( const auto &point : *route ) {
                    run.route.push_back( here.get_abs( point ) );
                }
            }
            run.site = here.get_abs( site );
            SDL_RaiseWindow( window );
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris city QA benchmark route length %u",
                         static_cast<unsigned>( run.route.size() ) );
            break;
        }
        if( !run.site ) {
            fail( "no reachable open-sky test point" );
        }
        return;
    }
    if( run.step < run.route.size() ) {
        const auto next = run.route[run.step];
        if( frame.origin == next ) {
            ++run.step;
            run.step_deadline = 0;
            return;
        }
        const Uint64 now = SDL_GetTicks();
        if( run.step_deadline ) {
            if( now >= run.step_deadline ) {
                fail( "walk to open-sky test point stalled" );
            }
            return;
        }
        const tripoint_rel_ms delta = next - frame.origin;
        const auto step_yaw = 180.f / 3.14159265358979323846f * std::atan2(
                                  static_cast<float>( delta.x() ), static_cast<float>( -delta.y() ) );
        yaw = step_yaw;
        if( std::abs( std::remainder( frame.camera.yaw - yaw, 360.f ) ) < .01f ) {
            queue_iris_city_step();
            run.step_deadline = now + 5000;
        }
        return;
    }
    if( compare_horizons && run.mode == 0 && !run.revision && run.route.empty() &&
        frame.origin == latest_scene->origin && frame.origin == you.pos_abs() &&
        latest_scene->sky.visible ) {
        // A native save can complete one queued movement before the first
        // presented frame, even after the fixture clears its destination.
        run.site = frame.origin;
    }
    if( frame.origin != *run.site || you.has_destination() ||
        latest_scene->origin != *run.site || !latest_scene->sky.visible ) {
        return;
    }
    if( !run.revision ) {
        bool selected = false;
        if( compare_horizons ) {
            selected = fp3d_shaderpacks::choose( "off" );
            get_options().get_option( "FP3D_LANDSCAPE" ).setValue( run.mode == 1 ? "false" : "true" );
            get_options().get_option( "FP3D_LANDSCAPE_DETAIL" ).setValue( run.mode == 2 ? "advanced" : "legacy" );
            ui_manager::invalidate_all_ui_adaptors();
            g->mark_main_ui_adaptor_resize();
        } else if( run.mode == 2 ) {
            selected = fp3d_shaderpacks::choose( "off" );
        } else {
            const fp3d_iris::shader_configuration settings = run.mode == 0 ?
                fp3d_iris::shader_configuration{} :
                fp3d_iris::shader_configuration{ {}, { { "TAA", "false" },
                                                          { "CLOUDS_TEMPORAL_UPSCALING", "1" } } };
            selected = fp3d_shaderpacks::apply_iris_configuration( settings );
        }
        if( !selected ) {
            fail( "could not select benchmark shader configuration" );
            return;
        }
        run.revision = compare_horizons || run.mode == 2 ? 0 : fp3d_shaderpacks::selected_iris_pack().revision;
        return;
    }
    if( gpu_live_world->iris_frame_revision() != *run.revision ) {
        return;
    }
    const Uint64 now = SDL_GetTicksNS();
    if( run.warmup_end == 0 ) {
        yaw = 31.f;
        pitch = -15.f;
        run.warmup_end = now + ( compare_horizons && run.mode == 2 ? 8000000000ULL : 3000000000ULL );
        return;
    }
    if( now < run.warmup_end ) {
        return;
    }
    if( !trace && !run.started ) {
        if( !run.csv.is_open() ) {
            run.csv.open( std::filesystem::u8path( directory ) / "world-frames.csv" );
            if( !run.csv ) {
                fail( "could not write benchmark results" );
                return;
            }
            run.csv << "mode,elapsed_ms,interval_ms,focused,width,height";
            if( compare_horizons ) {
                run.csv << ",regions,cache_hits,instances,batches,triangles,collection_ms";
            }
            run.csv << '\n';
        }
        run.started = run.previous_sample = now;
        run.previous_submission = frame.submission;
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris city QA benchmark start %s, outside=%d",
                     mode_names[run.mode], latest_scene->sky.visible );
    }
    const Uint64 duration = compare_horizons ? 6000000000ULL : 60000000000ULL;
    const Uint64 elapsed = now - run.started;
    if( !trace && elapsed <= duration ) {
        if( frame.submission != run.previous_submission ) {
            run.csv << mode_names[run.mode] << ',' << elapsed / 1e6 << ','
                    << ( now - run.previous_sample ) / 1e6 << ','
                    << ( SDL_GetKeyboardFocus() == window ) << ',' << texture_width << ',' << texture_height;
            if( compare_horizons ) {
                const auto &regions = horizons.visible();
                const auto hits = std::count_if( regions.begin(), regions.end(), []( const auto &region ) {
                    return region.data->cached;
                } );
                const auto &draws = gpu_live_world->horizons_draws();
                run.csv << ',' << regions.size() << ',' << hits << ',' << draws.instances << ',' << draws.batches
                        << ',' << draws.triangles << ',' << horizons_main_ms;
            }
            run.csv << '\n';
            run.previous_submission = frame.submission;
            run.previous_sample = now;
        }
        const double seconds = elapsed / 1e9;
        yaw = 31.f + 23.f * std::sin( seconds * 1.35 );
        pitch = -15.f - 10.f * std::sin( seconds * .8 );
        return;
    }
    constexpr std::array<std::array<float, 2>, 3> views{ {
        { 31.f, -22.f }, { 41.f, -16.f }, { 48.f, -28.f }
    } };
    const auto &view = views[run.captures];
    if( trace && !run.trace_armed ) {
        gpu_live_world->request_iris_trace(
            std::string( directory ) + "/trace-" + std::to_string( run.captures ), view[0], view[1] );
        run.trace_armed = true;
    }
    yaw = view[0];
    pitch = view[1];
    if( std::abs( frame.camera.yaw - yaw ) > .01f || std::abs( frame.camera.pitch - pitch ) > .01f ) {
        return;
    }
    const std::string file = std::string( directory ) + "/" + mode_names[run.mode] + "-" +
                             std::to_string( run.captures ) + ".bmp";
    std::unique_ptr<SDL_Surface, decltype( &SDL_DestroySurface )> pixels(
        SDL_RenderReadPixels( renderer, nullptr ), SDL_DestroySurface );
    if( !pixels || !SDL_SaveBMP( pixels.get(), file.c_str() ) ) {
        fail( SDL_GetError() );
        return;
    }
    run.trace_armed = false;
    if( ++run.captures == views.size() ) {
        if( trace ) {
            run.finished = true;
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris city QA trace complete" );
            return;
        }
        run.captures = 0;
        run.warmup_end = run.started = 0;
        run.revision.reset();
        if( ++run.mode == mode_names.size() ) {
            run.csv.close();
            if( !compare_horizons ) {
                run.finished = true;
                SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris city QA benchmark complete" );
            }
        }
    }
}

static void capture_iris_city_qa( const gpu_view_state &frame )
{
    static const char *horizons_directory = std::getenv( "CDDA_FP3D_HORIZONS_QA" );
    if( horizons_directory && *horizons_directory && world_generator && world_generator->active_world &&
        world_generator->active_world->world_name == "Horizons_QA" ) {
        benchmark_iris_city_qa( frame, horizons_directory, true );
        return;
    }
    static const char *directory = std::getenv( "CDDA_FP3D_IRIS_CITY_QA" );
    if( !directory || !*directory || !world_generator || !world_generator->active_world ||
        world_generator->active_world->world_name != "Iris_City_QA" ||
        frame.overhead ) {
        return;
    }
    static const bool benchmark = env_enabled( "CDDA_FP3D_IRIS_CITY_BENCHMARK" ) ||
                                  env_enabled( "CDDA_FP3D_IRIS_CITY_TRACE" );
    if( benchmark ) {
        benchmark_iris_city_qa( frame, directory );
        return;
    }
    if( !gpu_live_world->showing_iris() ) {
        return;
    }
    static unsigned capture = 0;
    static Uint64 settle_at = 0;
    static std::optional<tripoint_abs_ms> before_step;
    static Uint64 movement_deadline = 0;
    constexpr std::array<std::array<float, 2>, 10> angles{ {
        { 22.f, -6.f }, { 27.f, -9.f }, { 34.f, -12.f }, { 41.f, -15.f },
        { 48.f, -15.f }, { 41.f, -11.f }, { 36.f, -6.f }, { 31.f, 0.f },
        { 31.f, 0.f }, { 31.f, 0.f }
    } };
    if( capture == angles.size() ) {
        return;
    }
    const auto &angle = angles[capture];
    if( settle_at == 0 ) {
        yaw = angle[0];
        pitch = angle[1];
        settle_at = SDL_GetTicks() + ( capture == 0 ? 1800 : 0 );
        return;
    }
    if( SDL_GetTicks() < settle_at || std::abs( frame.camera.yaw - angle[0] ) > .01f ||
        std::abs( frame.camera.pitch - angle[1] ) > .01f ) {
        return;
    }
    if( capture == 8 ) {
        if( !before_step ) {
            before_step = frame.origin;
            movement_deadline = SDL_GetTicks() + 2000;
            queue_iris_city_step();
            return;
        }
        if( frame.origin == *before_step && SDL_GetTicks() < movement_deadline ) {
            return;
        }
    }
    const std::string file = std::string( directory ) + "/city-" + std::to_string( capture ) + ".bmp";
    std::unique_ptr<SDL_Surface, decltype( &SDL_DestroySurface )> pixels(
        SDL_RenderReadPixels( renderer, nullptr ), SDL_DestroySurface );
    if( !pixels || !SDL_SaveBMP( pixels.get(), file.c_str() ) ) {
        SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris city QA capture failed: %s", SDL_GetError() );
        capture = angles.size();
        return;
    }
    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris city QA captured %u, yaw %.1f, pitch %.1f, moved %d",
                 capture, frame.camera.yaw, frame.camera.pitch,
                 before_step && frame.origin != *before_step );
    ++capture;
    settle_at = 0;
}

bool world_presentation_paced()
{
    return enabled && available && in_world && world_input && draw_permitted &&
           latest_scene && gpu_live_world && !preloading_iris && !curtain_peek &&
           !panel_input && !quick_wheel_input && !aiming_input && !context_dropdown;
}

bool queue_world_turn_redraw()
{
    if( test_mode || !world_presentation_paced() || !gpu_live_world->texture() ) {
        return false;
    }
    turn_redraw_request.request();
    return true;
}

bool consume_world_turn_redraw()
{
    // Let an already-built auto-route snapshot reach the GPU before doing
    // another identical round of CPU preparation for the next snapshot.
    // The next step still executes natively: only visual work is staggered.
    if( queued_walk_center && fp3d::walk_redraw::previous_action_followed_destination &&
        gpu_live_world && latest_scene ) {
        const auto &submitted = gpu_views.submitted_view();
        if( !gpu_live_world->ready() ||
            ( submitted && submitted->render_generation != latest_scene->render_generation ) ) {
            return false;
        }
    }
    return turn_redraw_request.consume();
}

bool queue_walk_snapshot( const tripoint_abs_ms &position )
{
    static const bool qa_eager_walk = env_enabled( "CDDA_FP3D_QA_EAGER_WALK_CAPTURE" );
    static const bool qa_eager_auto = env_enabled( "CDDA_FP3D_QA_EAGER_AUTO_CAPTURE" );
    const bool automatic = fp3d::walk_redraw::previous_action_followed_destination;
    if( automatic ) {
        // Preserve an already-built snapshot when it still needs to reach
        // the GPU. Never accumulate more than one pending tile or wait here.
        const auto *scene = latest_scene ? &*latest_scene : nullptr;
        if( qa_eager_auto || !world_presentation_paced() || !scene || queued_walk_center ||
            rl_dist( scene->origin, position ) != 1 ) {
            return false;
        }
        const auto &submitted = gpu_views.submitted_view();
        if( !submitted || submitted->render_generation == scene->render_generation ) {
            return false;
        }
    }
    const bool queued = !qa_eager_walk && accepted_walk && *accepted_walk == position &&
                        latest_scene && latest_scene->origin != position &&
                        latest_scene->origin.z() == position.z() &&
                        !camera_transition.active( SDL_GetTicks() ) && queue_world_turn_redraw();
    if( queued ) {
        // Feed every confirmed tile into the follower, even when no scene
        // will be displayed for this step. Skipping two tiles at once would
        // look like a teleport to the camera and reset its smoothing.
        camera.confirm( position, SDL_GetTicks(), true, true );
        queued_walk_center = position;
        fp3d_regression::stage_sample( automatic ? "auto_walk_snapshot_deferred" :
                                       "walk_snapshot_deferred", 0 );
    }
    return queued;
}

bool holds_walk_texture( const tripoint_abs_ms &center )
{
    return queued_walk_center && *queued_walk_center == center && world_presentation_paced() &&
           gpu_live_world->texture();
}

unsigned presentation_interval( unsigned fallback )
{
    if( avatar_preview && avatar_preview->visible_recently( SDL_GetTicks() ) &&
        get_option<int>( "FP3D_FPS_LIMIT" ) == 0 ) {
        return std::min( fallback, 16u );
    }
    const unsigned interval = framegen_interval();
    return interval && gpu_live_world->framegen_available() ? interval : fallback;
}

void clear_tile_tracers()
{
    world_projectiles.clear();
}

void draw_tile_tracers()
{
    if( view_3d() || peer_session ) {
        return;
    }
    SDL_Renderer *target = get_sdl_renderer().get();
    if( ( !in_world && !is_native_menu_demo_worker() ) || !tilecontext || !g || !target || !use_tiles ) {
        world_projectiles.clear();
        return;
    }
    const auto now = SDL_GetTicks();
    const int w = tilecontext->get_tile_width();
    const int h = tilecontext->get_tile_height();
    map &here = reality_bubble();
    const auto center = [&]( const tripoint_abs_ms &p ) {
        return tilecontext->player_to_screen( here.get_bub( p ).xy() ) +
               point( w / 2, tilecontext->is_isometric() ? h - w / 4 : h / 2 );
    };
    const auto links = in_world && get_creature_tracker().continuous_projection() ?
                       realtime::seen_monster_tethers( get_avatar(), here ) :
                       std::vector<realtime::monster_tether_line>{};
    if( world_projectiles.empty() && links.empty() && fp3d_spell_fx::local.empty() ) {
        return;
    }
    int width = 0, height = 0;
    GetLogicalRenderSize( target, &width, &height );
    if( width <= 0 || height <= 0 ) {
        SDL_GetCurrentRenderOutputSize( target, &width, &height );
    }
    const SDL_Rect clip{ static_cast<int>( viewport_x * width ), static_cast<int>( viewport_y * height ),
                         static_cast<int>( viewport_width * width ), static_cast<int>( viewport_height * height ) };
    if( !fp3d_spell_fx::local.empty() ) {
        fp3d_spell_fx::draw( fp3d_spell_fx::local, target, nullptr, clip, g->ter_view_p.z(),
        [&]( const tripoint_abs_ms &p, float ) {
            const auto pt = center( p );
            return SDL_FPoint{ static_cast<float>( pt.x ), static_cast<float>( pt.y ) };
        }, [&]( const tripoint_abs_ms &p ) {
            return realtime::sees_tile( get_avatar(), here, here.get_bub( p ) );
        }, w );
    }
    if( world_projectiles.empty() && links.empty() ) {
        return;
    }
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;
    const auto endpoint = [&]( const tripoint_abs_ms &tile, double dx, double dy ) {
        const point c = center( tile );
        const point u = center( tile + point::east ) - c;
        const point v = center( tile + point::south ) - c;
        return SDL_FPoint{ static_cast<float>( c.x + dx * u.x + dy * v.x ),
                           static_cast<float>( c.y + dx * u.y + dy * v.y ) };
    };
    vertices.reserve( world_projectiles.size() * 20 + links.size() * 4 );
    indices.reserve( world_projectiles.size() * 30 );
    const auto tracer_strip = [&]( const auto &a, const auto &b, const auto &c, const auto &d,
                                   int green, int blue, int alpha, float red ) {
        const SDL_FColor tail{ red, green / 255.f, blue / 255.f, 0.f };
        const SDL_FColor head{ red, green / 255.f, blue / 255.f, alpha / 255.f };
        const int i = vertices.size();
        vertices.push_back( { { a[0], a[1] }, tail, {} } );
        vertices.push_back( { { b[0], b[1] }, head, {} } );
        vertices.push_back( { { c[0], c[1] }, head, {} } );
        vertices.push_back( { { d[0], d[1] }, tail, {} } );
        indices.insert( indices.end(), { i, i + 1, i + 2, i, i + 2, i + 3 } );
    };
    for( auto it = world_projectiles.begin(); it != world_projectiles.end(); ) {
        if( !it->animation_start ) {
            it->animation_start = now;
        }
        const auto elapsed = now - *it->animation_start;
        if( elapsed >= fp3d_projectile_fx::duration( it->type, it->path.size() - 1, true, it->realtime ) ||
            !fp3d_projectile_fx::uses_tracer( it->type, true ) ||
            it->path.front().z() != g->ter_view_p.z() ) {
            it = world_projectiles.erase( it );
            continue;
        }
        const auto from = endpoint( it->path.front(), it->offsets.start[0], it->offsets.start[1] );
        const auto to = endpoint( it->path.back(), it->offsets.end[0], it->offsets.end[1] );
        if( elapsed == 0 && it->type == fp3d_projectile_fx::kind::npc_bullet &&
            is_native_menu_demo_worker() && env_enabled( "CDDA_FP3D_QA_MENU_TRACERS" ) ) {
            std::cerr << "[menu] NPC tracer " << from.x << " " << from.y << " "
                      << to.x << " " << to.y << std::endl;
        }
        const float red = fp3d_projectile_fx::trace_color( it->type )[0];
        const auto strip = [&]( const auto &a, const auto &b, const auto &c, const auto &d,
                                int green, int blue, int alpha ) {
            tracer_strip( a, b, c, d, green, blue, alpha, red );
        };
        fp3d_projectile_fx::tracer_strips( from.x, from.y, to.x, to.y, w,
                                         fp3d_projectile_fx::tracer_at( elapsed, it->type, it->realtime ), strip, it->type );
        ++it;
    }
    for( const auto &link : links ) {
        if( link.z != g->ter_view_p.z() ) {
            continue;
        }
        const auto project = [&]( double x, double y ) {
            const auto ix = static_cast<int>( std::floor( x ) );
            const auto iy = static_cast<int>( std::floor( y ) );
            const tripoint_abs_ms tile( ix, iy, link.z );
            return endpoint( tile, x - ix - .5, y - iy - .5 );
        };
        const auto a = project( link.from_x, link.from_y );
        const auto b = project( link.to_x, link.to_y );
        const float span = std::hypot( b.x - a.x, b.y - a.y );
        if( span < .1f ) {
            continue;
        }
        const float half_width = std::clamp( w * .038f, 1.0f, 3.5f ) / span;
        const float ox = ( a.y - b.y ) * half_width;
        const float oy = ( b.x - a.x ) * half_width;
        const SDL_FColor color = link.tongue ? SDL_FColor{ .91f, .45f, .63f, .90f } :
                                 SDL_FColor{ .64f, .35f, .46f, .88f };
        const int i = vertices.size();
        vertices.push_back( { { a.x + ox, a.y + oy }, color, {} } );
        vertices.push_back( { { a.x - ox, a.y - oy }, color, {} } );
        vertices.push_back( { { b.x - ox, b.y - oy }, color, {} } );
        vertices.push_back( { { b.x + ox, b.y + oy }, color, {} } );
        indices.insert( indices.end(), { i, i + 1, i + 2, i, i + 2, i + 3 } );
    }
    if( indices.empty() ) {
        return;
    }
    SDL_Rect previous;
    const bool clipped = SDL_RenderClipEnabled( target );
    SDL_GetRenderClipRect( target, &previous );
    SDL_SetRenderClipRect( target, &clip );
    SDL_BlendMode blend;
    SDL_GetRenderDrawBlendMode( target, &blend );
    SDL_SetRenderDrawBlendMode( target, SDL_BLENDMODE_BLEND );
    SDL_RenderGeometry( target, nullptr, vertices.data(), vertices.size(), indices.data(), indices.size() );
    SDL_SetRenderDrawBlendMode( target, blend );
    SDL_SetRenderClipRect( target, clipped ? &previous : nullptr );
}

void compose()
{
    fp3d_input::poll_player_cache();
    if( transition_redraw_pending && !camera_transition.active( SDL_GetTicks() ) ) {
        transition_redraw_pending = false;
        // Returning to the eye also restores the native first-person roof mask.
        ui_manager::invalidate_all_ui_adaptors();
        if( g ) {
            g->mark_main_ui_adaptor_resize();
        }
    }
    gpu_views.begin_composition();
    const bool show_midpoint = gpu_live_world &&
                               gpu_live_world->begin_framegen_presentation( framegen_interval() != 0 );
    auto preparation = fp3d_gpu::preparation_mode::defer;
    const bool panel_highlight = panel_input && !realtime_panel_input && turn_based() &&
                                 !placement_view && !restore_placement_frame;
    const bool player_menu = player_dialogue_view() || player_panel_view();
    const unsigned desired_pickup_revision = panel_highlight && pickup_source_highlight ? pickup_revision : 0;
    if( !show_midpoint && gpu_live_world && ( active() || panel_highlight || player_menu ) &&
        ( in_world || preloading_iris ) &&
        latest_scene &&
        !gpu_world_qa_pending ) {
        const auto &submitted = gpu_views.submitted_view();
        const bool pickup_changed = ( submitted ? submitted->pickup_revision : 0 ) != desired_pickup_revision;
        const bool same_atlas = submitted && !construction_preview &&
                                submitted->material_revision == fp3d_materials::revision() &&
                                submitted->overhead == visual_overhead();
        bool materials_current = same_atlas && submitted->contents_generation == contents_generation;
        // Reuse the last complete world texture while the panel is being used.
        // The optional player pose must not compete with pointer feedback or
        // submit a full Iris background pass at the UI frame rate.
        const Uint64 now = SDL_GetTicks();
        const bool panel_pose_due = player_panel_view() &&
                                    ( panel_pointer_at == 0 || now - panel_pointer_at >= 100 ) &&
                                    ( panel_pose_frame_at == 0 || now - panel_pose_frame_at >= 100 );
        if( !panel_highlight || pickup_changed || panel_pose_due ) {
            // A new simulation tick often moves actors without introducing any new art.
            // Verify the actual requests before overlapping CPU work with the last submission.
            if( same_atlas && !materials_current && !pickup_changed && !panel_input && in_world &&
                !preloading_iris && !horizons_materials_dirty && !framegen_requested() &&
                ( peer_session || ( g && get_creature_tracker().continuous_projection() ) ) &&
                !gpu_live_world->ready() ) {
                fp3d_regression::turn_probe check( "gpu_material_residency" );
                materials_current = fp3d_materials::scene_materials_resident( *latest_scene, horizons.visible() );
            }
            preparation = gpu_live_world->preparation( materials_current && !pickup_changed );
        }
    }
    if( preparation != fp3d_gpu::preparation_mode::defer ) {
        const auto area = viewport_pixels();
        if( area[2] > 0 && area[3] > 0 ) {
            texture_width = area[2];
            texture_height = area[3];
        }
        const auto now = SDL_GetTicks();
        if( motion_tick && !peer_session ) {
            update_local_motion( *motion_tick, player_motion.death ? 1.0 : motion_fraction, now );
        }
        const auto pose = camera_pose( now );
        const bool in_camera_transition = camera_transition.active( now );
        const bool render_overhead = visual_overhead();
        const auto landscape_mode = fp3d_horizons::selected_mode();
        const int landscape_distance = landscape_mode == fp3d_horizons::mode::advanced ?
                                       get_option<int>( "FP3D_HORIZONS_DISTANCE" ) : 0;
        static auto applied_landscape = landscape_mode;
        static int applied_distance = landscape_distance;
        static std::optional<tripoint_abs_ms> far_work_origin;
        static std::optional<fp3d_camera::pose> far_work_pose;
        if( applied_landscape != landscape_mode || applied_distance != landscape_distance ) {
            applied_landscape = landscape_mode;
            applied_distance = landscape_distance;
            far_work_origin.reset();
            far_work_pose.reset();
            gpu_live_world->invalidate_iris_camera_history();
            horizons_materials_dirty = true;
        }
        // Mode changes can reuse a camera frame captured without legacy patches.
        // Restore just the distant rings before resolving their material slots.
        if( !peer_session && in_world && landscape_mode == fp3d_horizons::mode::legacy ) {
            horizons_materials_dirty |= fp3d_snapshot::ensure_legacy_landscape( *latest_scene );
        }
        if( !peer_session && in_world && latest_scene->origin.z() >= 0 && !latest_scene->player_blind &&
            landscape_mode == fp3d_horizons::mode::advanced ) {
            const auto collection_started = std::chrono::steady_clock::now();
            static const bool no_far_budget = env_enabled( "CDDA_FP3D_QA_DISABLE_HORIZONS_BUDGET" );
            // Native auto-walk and vehicles also change the actual origin;
            // they need not have an active avatar step-animation record.
            const bool new_world_step = far_work_origin && *far_work_origin != latest_scene->origin;
            const bool fast_turn = far_work_pose &&
                                   ( std::abs( std::remainder( pose.yaw - far_work_pose->yaw, 360.f ) ) >= 5.f ||
                                     std::abs( pose.pitch - far_work_pose->pitch ) >= 5.f );
            far_work_origin = latest_scene->origin;
            far_work_pose = pose;
            const bool foreground_busy = ( new_world_step || fast_turn ) && !no_far_budget;
            if( foreground_busy ) {
                fp3d_regression::stage_sample( "horizons_foreground_busy", 0 );
            }
            // Old frames and native terrain always prepare first. This gate
            // only limits optional far capture and publishes no new holes.
            horizons_materials_dirty |= horizons.update( latest_scene->origin,
                                       latest_scene->camera_terrain_bounds,
                                       pose.eye.x, pose.eye.y, pose.yaw, pose.eye.height,
                                       texture_height,
                                       landscape_distance,
                                       get_option<int>( "FP3D_HORIZONS_QUALITY" ),
                                       get_option<int>( "FP3D_HORIZONS_LOAD" ),
                                       get_option<bool>( "FP3D_HORIZONS_LOD_HYSTERESIS" ),
                                       get_option<bool>( "FP3D_HORIZONS_LOD_TRANSITIONS" ),
                                       get_option<bool>( "FP3D_HORIZONS_CACHE" ),
                                       foreground_busy );
            horizons_main_ms = std::chrono::duration<double, std::milli>(
                                   std::chrono::steady_clock::now() - collection_started ).count();
        } else {
            horizons.clear();
            far_work_origin.reset();
            far_work_pose.reset();
            horizons_main_ms = 0;
        }
        prepare_gpu_world( *latest_scene, pose, render_overhead,
                           preparation == fp3d_gpu::preparation_mode::reuse_materials && !horizons_materials_dirty, now );
        if( gpu_world_qa_pending ) {
            if( player_panel_view() ) {
                panel_pose_frame_at = now;
            }
            pending_gpu_view = gpu_view_state{ pose, latest_scene->origin,
                latest_scene->geometry_generation, latest_scene->render_generation,
                gpu_world_qa_pending->material_revision, render_overhead,
                static_cast<float>( gpu_world_qa_pending->width ) / gpu_world_qa_pending->height,
                overhead_pointer_reach(), desired_pickup_revision, contents_generation
            };
            pending_gpu_view->camera_transition = in_camera_transition;
            pending_gpu_view->placement = placement_view;
            pending_gpu_view->structure_opacity = render_overhead ?
                    fp3d_camera::open_structure_opacity( orbit_camera.distance ) : 1.f;
        }
    } else if( !show_midpoint && !in_world && !preloading_iris && !gpu_world_qa_pending &&
               gpu_live_world && view_3d() && loading_ui::active() ) {
        // Use the normal per-frame upload step before the first world frame.
        static const bool disable_preload = env_enabled( "CDDA_FP3D_PLAYER_QA_NO_GPU_PRELOAD" );
        if( !disable_preload ) {
            gpu_live_world->advance_player_preload( get_option<std::string>( "FP3D_PLAYER_VRM" ) );
        }
    }
    SDL_Texture *native_view = gpu_live_world ? gpu_live_world->presentation_texture() :
                               gpu_world_qa_preview && !gpu_world_qa_composited ?
                               gpu_world_qa_preview->color() : nullptr;
    // Dropdowns and the Q wheel use the same presented world as gameplay.
    // The wheel freezes the last real world frame and draws only UI over it.
    if( !preloading_iris && native_view &&
        ( gpu_live_world ? ( active() || player_menu || quick_wheel_input ||
                            context_dropdown || ( peer_session && peer_modal ) ) &&
          in_world && !curtain_peek : modern_2d_world() ) ) {
        int width = 0;
        int height = 0;
        GetLogicalRenderSize( renderer, &width, &height );
        if( width <= 0 || height <= 0 ) {
            SDL_GetCurrentRenderOutputSize( renderer, &width, &height );
        }
        const SDL_FRect view = viewport_width > 0 && viewport_height > 0 ?
                               SDL_FRect{ viewport_x * width, viewport_y * height,
                                          viewport_width * width, viewport_height * height } :
                               SDL_FRect{ 0, 0, static_cast<float>( width ), static_cast<float>( height ) };
        const bool composed = SDL_RenderTexture( renderer, native_view, nullptr, &view );
        if( quick_wheel_input && gpu_live_world ) {
            // Overlay-only presentations cannot advance world or FSR history.
            return;
        }
        if( gpu_live_world && composed ) {
            gpu_views.world_composed();
        }
        if( !gpu_live_world ) {
            gpu_world_qa_composited = composed;
        } else if( composed && !player_menu && !placement_view ) {
            const auto &frame = gpu_views.target_view();
            const SDL_Rect view_clip{ static_cast<int>( view.x ), static_cast<int>( view.y ),
                                      static_cast<int>( view.w ), static_cast<int>( view.h ) };
            if( frame && !player_motion.death && realtime_player_position ) {
                draw_monster_bars( *frame, view );
            }
#if defined(_WIN32)
            if( frame && !player_motion.death && realtime_player_position ) {
                draw_room_names( frame->camera, frame->origin, view_clip, frame->aspect,
                                 frame->overhead );
                const auto *peer = fp3d_multiplayer::peer_view::presented;
                if( peer_session && peer && frame->overhead ) {
                    draw_overhead_sound_markers( frame->camera, frame->origin, view_clip, frame->aspect,
                                                 peer->sound_markers );
                }
            }
#endif
            const auto *spell_view = peer_session ? fp3d_multiplayer::peer_view::presented : nullptr;
            const auto *spell_area = peer_session ? ( spell_view ? spell_view->visible_spell_overlay() : nullptr ) :
                                     ( fp3d_spell_mode::overlay ? &*fp3d_spell_mode::overlay : nullptr );
            if( frame && !player_motion.death && realtime_player_position && spell_area ) {
                fp3d_realtime_range::draw_spell_3d( renderer, view_clip, frame->origin, frame->camera,
                                                   frame->aspect, spell_area );
            }
            if( frame && !player_motion.death && realtime_player_position && ( !peer_session || spell_view ) ) {
                auto &events = spell_view ? spell_view->spell_effects : fp3d_spell_fx::local;
                if( !events.empty() ) {
                    fp3d_spell_fx::draw_world( events, renderer, view_clip, frame->origin, frame->camera,
                                               frame->aspect, [&]( const tripoint_abs_ms &p ) {
                        return p == frame->origin || presented_tile_visible( p );
                    } );
                }
            }
            if( frame && !frame->overhead && !player_motion.death && modern_throw::preview_range > 0 ) {
                draw_throw_preview( *frame );
            }
            // Each view already gates weapon ranges to overhead. A spell's
            // reach stays visible even while its impact reply is in flight.
            if( frame && !player_motion.death ) {
                const int radius = peer_session ? ( spell_view ? spell_view->displayed_aim_range : 0 ) :
                                   fp3d_realtime_range::radius;
                if( radius > 0 && realtime_player_position &&
                    realtime_player_position->z == frame->origin.z() ) {
                    const auto [x, y, z] = *realtime_player_position;
                    const float dx = static_cast<float>( x - frame->origin.x() - .5 );
                    const float dy = static_cast<float>( y - frame->origin.y() - .5 );
                    const bool square = peer_session ? spell_view && spell_view->displayed_square_spell :
                                        fp3d_realtime_range::square_spell;
                    fp3d_realtime_range::draw( renderer, view_clip, radius, [&]( SDL_FPoint d )
                    -> std::optional<SDL_FPoint> {
                        const auto p = fp3d_camera::project( frame->camera, frame->aspect,
                                                            dx + d.x, .04f, dy + d.y );
                        if( !p ) { return std::nullopt; }
                        return SDL_FPoint{ view.x + ( ( *p )[0] + 1.f ) * .5f * view.w,
                                           view.y + ( 1.f - ( *p )[1] ) * .5f * view.h };
                    }, square );
                }
            }
            if( peer_session ) {
                return;
            }
            if( frame && frame->overhead && !player_motion.death ) {
                draw_map_overlays( frame->camera, frame->origin, view_clip, frame->aspect );
                draw_vertical_markers( frame->camera, frame->origin, view_clip, frame->aspect );
                if( aiming_input ) {
                    draw_aiming_markers( frame->camera, frame->origin, view_clip, frame->aspect );
                }
            } else if( frame && !player_motion.death ) {
                if( realtime_player_position ) {
                    draw_map_overlays( frame->camera, frame->origin, view_clip, frame->aspect );
                }
                if( !fp3d_regression::vehicle_fixture_ready() ||
                    ( !std::getenv( "CDDA_FP3D_VEHICLE_QA_CARTS" ) &&
                      !std::getenv( "CDDA_FP3D_VEHICLE_QA_CABINS" ) ) ) {
                    draw_gpu_hand_and_reticle( view, *frame, gpu_live_world->showing_world_hand() );
                }
                capture_iris_city_qa( *frame );
            }
            if( frame && !player_motion.death ) {
                if( fp3d_attack_bar::progress && realtime_player_position ) {
                    // First person and close third-person views have no visible feet.
                    float bar_x = view.x + view.w * .5f;
                    float bar_y = view.y + view.h * .69f;
                    float scale = view.h * .082f;
                    if( frame->overhead || third_person_view ) {
                        const auto [x, y, z] = *realtime_player_position;
                        if( z == frame->origin.z() ) {
                            const auto feet = fp3d_camera::project( frame->camera, frame->aspect,
                                              static_cast<float>( x - frame->origin.x() - .5 ), .02f,
                                              static_cast<float>( y - frame->origin.y() - .5 ) );
                            if( feet && std::abs( ( *feet )[0] ) < .9f && ( *feet )[1] > -.55f &&
                                ( *feet )[1] < 1.f ) {
                                bar_x = view.x + ( ( *feet )[0] + 1.f ) * .5f * view.w;
                                bar_y = view.y + ( 1.f - ( *feet )[1] ) * .5f * view.h;
                                scale = view.w / ( 2.f * fp3d_camera::horizontal_tangent() * ( *feet )[2] );
                            }
                        }
                    }
                    fp3d_attack_bar::draw( renderer, view, bar_x, bar_y, scale );
                }
                if( fp3d_reload_ring::progress && realtime_player_position ) {
                    if( frame->overhead || third_person_view ) {
                        const auto [x, y, z] = *realtime_player_position;
                        if( z == frame->origin.z() ) {
                            const float head = player_motion.crouching ? 1.10f : fp3d_camera::eye_height;
                            const auto marker = fp3d_camera::project( frame->camera, frame->aspect,
                                                static_cast<float>( x - frame->origin.x() - .5 ),
                                                frame->overhead ? .02f : head,
                                                static_cast<float>( y - frame->origin.y() - .5 ) );
                            if( marker ) {
                                const float scale = view.w / ( 2.f * fp3d_camera::horizontal_tangent() *
                                                               std::max( ( *marker )[2], .05f ) );
                                const float lift = frame->overhead ? std::clamp( scale * .75f, 20.f, 90.f ) :
                                                   std::clamp( scale * .40f, 16.f, 65.f );
                                fp3d_reload_ring::draw( renderer, view,
                                                        view.x + ( ( *marker )[0] + 1.f ) * .5f * view.w,
                                                        view.y + ( 1.f - ( *marker )[1] ) * .5f * view.h - lift,
                                                        scale );
                            }
                        }
                    } else {
                        // The first-person camera has no visible avatar head.
                        fp3d_reload_ring::draw( renderer, view, view.x + view.w * .5f,
                                                view.y + view.h * .61f, view.h * .065f );
                    }
                }
                draw_npc_speech( frame->camera, frame->origin, view_clip, frame->aspect, frame->overhead );
                if( frame->overhead ) {
                    draw_overhead_sound_markers( frame->camera, frame->origin, view_clip, frame->aspect,
                                                 sounds::get_realtime_markers() );
                }
            }
            if( frame ) {
                sample_player_frames( *frame );
                capture_player_switch_qa( *frame );
                if( frame->overhead && std::getenv( "CDDA_FP3D_HORIZONS_QA" ) ) {
                    capture_iris_city_qa( *frame );
                }
                capture_iris_feature_qa( *frame );
                const unsigned shots = std::getenv( "CDDA_FP3D_VEHICLE_QA_INTERIOR" ) ? 1 :
                                       std::getenv( "CDDA_FP3D_VEHICLE_QA_CABINS" ) ? 12 :
                                       std::getenv( "CDDA_FP3D_VEHICLE_QA_CARTS" ) ? 22 :
                                       std::getenv( "CDDA_FP3D_VEHICLE_QA_BIKES" ) ? 12 : 5;
                if( vehicle_qa_capture < shots ) {
                    if( const auto expected = vehicle_qa_camera(); expected &&
                        std::abs( frame->camera.yaw - expected->yaw ) < .01f &&
                        std::abs( frame->camera.pitch - expected->pitch ) < .01f ) {
                        const Uint64 now = SDL_GetTicks();
                        if( !vehicle_qa_settle ) {
                            vehicle_qa_settle = now + 750;
                        } else if( now >= vehicle_qa_settle ) {
                            const std::string folder = std::getenv( "CDDA_FP3D_VEHICLE_QA" );
                            const std::string name = folder + "/vehicle-" +
                                                     std::to_string( vehicle_qa_capture ) + ".bmp";
                            const SDL_Surface_Ptr pixels( SDL_RenderReadPixels( renderer, nullptr ) );
                            if( !pixels || !SDL_SaveBMP( pixels.get(), name.c_str() ) ) {
                                SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Vehicle QA screenshot: %s", SDL_GetError() );
                                vehicle_qa_capture = shots;
                            } else {
                                ++vehicle_qa_capture;
                                vehicle_qa_settle = 0;
                            }
                        }
                    }
                }
            }
            if( death_camera ) {
                const float t = death_ease( static_cast<float>( SDL_GetTicks() - death_camera->started ) /
                                            death_cinematic_ms );
                SDL_BlendMode old_blend;
                Uint8 r, g, b, a;
                SDL_GetRenderDrawBlendMode( renderer, &old_blend );
                SDL_GetRenderDrawColor( renderer, &r, &g, &b, &a );
                SDL_SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_BLEND );
                SDL_SetRenderDrawColor( renderer, 12, 7, 7, static_cast<Uint8>( 110.f * t ) );
                SDL_RenderFillRect( renderer, &view );
                SDL_SetRenderDrawColor( renderer, r, g, b, a );
                SDL_SetRenderDrawBlendMode( renderer, old_blend );
            }
            fp3d_regression::iris_water_qa_capture( renderer );
        }
    }
    draw_tile_tracers();
}

player_preview_frame player_model_preview( int edge, fp3d_player_model::player_action action,
        float heading, float zoom, std::optional<fp3d_player_model::activity_action> activity )
{
    const auto selection = get_option<std::string>( "FP3D_PLAYER_VRM" );
    if( selection.empty() ) {
        return {};
    }
    if( !renderer || !SDL_GetGPURendererDevice( renderer ) ) {
        return { nullptr, fp3d_ui::text( "The current renderer can't preview player models.", "当前渲染器无法预览人物模型。" ) };
    }
    if( !avatar_preview ) {
        avatar_preview = std::make_unique<model_preview>( renderer );
    }
    const auto wind = avatar_wind( latest_scene ? latest_scene->weather : fp3d_weather::state{}, SDL_GetTicks(), {} );
    return avatar_preview->draw( selection, edge, action, heading, zoom, wind, activity );
}

void reload_player_model( bool populate_disk )
{
    if( avatar_preview ) {
        avatar_preview->reload( populate_disk );
    }
    if( gpu_live_world ) {
        gpu_live_world->reload_player_model( populate_disk );
    }
}

void release()
{
    fp3d_hit_marker::reset();
    release_world_caches();
    turn_redraw_request.satisfied();
    horizons.clear();
    camera_drag.cancel();
    overhead_pan = {};
    reset_pointer_room();
    curtain_peek.reset();
    fp3d_entry::reset();
    fp3d_modern_ui::clear_resume();
    menu_background.reset();
    if( gpu_world_qa_preview ) {
        SDL_FlushRenderer( renderer );
        SDL_WaitForGPUIdle( gpu_world_qa_preview->device() );
        gpu_world_qa_preview.reset();
    }
    gpu_world_qa_composited = false;
    fp3d_shaderpacks::stop_iris_compilation();
    fp3d_shaderpacks::set_iris_gpu_device( nullptr );
    avatar_preview.reset();
    gpu_live_world.reset();
    fp3d_materials::release();
    if( requested() ) {
        SDL_SetWindowRelativeMouseMode( window, false );
    }
    renderer = nullptr;
    window = nullptr;
    gpu_world_qa_attempted = false;
    available = enabled = selftest = gpu_2d_available = false;
    projected_teammates.clear();
    realtime_panel_input = panel_input = modern_aiming = aiming_input = quick_wheel_input = false;
    aimed_creature.reset();
    aimed_tile.reset();
    world_projectiles.clear();
    modern_2d = in_world = world_input = construction_input = overlay_input = context_dropdown = false;
    player_motion = {};
    player_face_hp.reset();
    player_face_hurt_at.reset();
    death_camera.reset();
    player_location = {};
    player_melee_facing = {};
    player_air_position.reset();
    player_drag_look.reset();
    overhead_view = false;
    placement_picker = placement_view = restore_placement_frame = false;
    third_person_view = transition_overhead = transition_third = false;
    third_camera_locked = true;
    third_distance = fp3d_camera::third_default_distance;
    third_boom_length = 0.f;
    third_boom_tick = 0;
    third_aim_blend = 0.f;
    realtime_weapon_raised = false;
    modern_reach::reticle = modern_reach::cue::off;
    realtime_aim_steadiness.reset();
    camera_transition.reset();
    transition_redraw_pending = false;
    orbit_dragging = false;
    pointer.inside = false;
    secondary_select_pending = false;
    secondary_select_tile.reset();
    dispatched_secondary_tile.reset();
    draw_permitted = true;
    latest_scene.reset();
    world_sprite_steps.reset();
    world_creature_steps.reset();
    construction_preview.reset();
    latest_2d_hud.reset();
    camera.reset();
    boarded_camera.reset();
    held_swing.reset();
    swing_pending = false;
    accepted_walk.reset();
}
namespace aiming
{
void set_active( bool active )
{
    modern_aiming = active;
    reticle_steadiness.reset();
    reticle_aim_menu = false;
    reticle_aim_action.clear();
    orbit_dragging = false;
    if( !active ) {
        aimed_creature.reset();
        aimed_tile.reset();
    }
    set_input_context( active ? "TARGET" : "DEFAULTMODE" );
}

bool active()
{
    return aiming_input;
}

bool reticle()
{
    return aiming_input && enabled && !overhead_view;
}

void set_reticle_steadiness( std::optional<float> value )
{
    reticle_steadiness = value;
}

bool menu_open()
{
    return reticle_aim_menu;
}

void set_menu_open( bool open )
{
    reticle_aim_menu = open && reticle();
    reticle_aim_action.clear();
    sync_mouse();
}

std::string take_action()
{
    std::string action;
    action.swap( reticle_aim_action );
    return action;
}

void set_target( std::optional<tripoint_abs_ms> position )
{
    aimed_creature = position;
}

std::optional<tripoint_abs_ms> target()
{
    return aiming_input ? aimed_creature : std::nullopt;
}

void set_aim_tile( std::optional<tripoint_abs_ms> position )
{
    aimed_tile = position;
}

std::optional<tripoint_abs_ms> aim_tile()
{
    return aiming_input ? aimed_tile : std::nullopt;
}

std::optional<tripoint_abs_ms> pick( const point &mouse )
{
    update_pointer( mouse.x, mouse.y );
    return pointer_tile();
}
}
} // namespace fp3d_compositor

void modern_reach::play_thrust()
{
    using namespace fp3d_compositor;
    if( !view_3d() || player_motion.death ) {
        return;
    }
    thrust_swing = swing_pending = true;
    // The guest viewport has no native avatar. Start the same one-shot from
    // the acknowledged strike, even for a miss or a release between frames.
    player_motion.activities.one_shot = fp3d_player_model::activity_event{
        fp3d_player_model::activity_action::melee_thrust, ++player_activity_sequence
    };
    player_activity_timestamp = SDL_GetTicks();
}

void weapon_mode::show( bool open )
{
    wheel_open = open;
    fp3d_compositor::sync_mouse();
}

bool weapon_mode::input_allowed()
{
    using namespace fp3d_compositor;
    return ( peer_session ? !peer_modal : world_input ) && !panel_input && !aiming_input &&
           !quick_wheel_input && !context_dropdown && !curtain_peek && !reticle_aim_menu;
}
#endif
