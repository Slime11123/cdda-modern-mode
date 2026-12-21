#pragma once
#ifndef CATA_SRC_FP3D_COMPOSITOR_H
#define CATA_SRC_FP3D_COMPOSITOR_H

#if defined(TILES) && defined(ENABLE_FP3D)
#include <cstdint>
#include <string>
#include <array>
#include <vector>
#include "fp3d_targeting.h"
#include "fp3d_scene.h"
#include "fp3d_input.h"
#include "fp3d_hud.h"
#include "fp3d_player_model.h"

#include "sdl_wrappers.h"
#include "coordinates.h"
#include "point.h"

// SDL3 GPU compositor, called only from the existing game thread.
namespace fp3d_snapshot
{
struct scene_snapshot;
}
class avatar;
class item;
class map;
namespace fp3d_player_model
{
enum class player_action : unsigned;
enum class activity_action : unsigned;
}
namespace fp3d_projectile_fx
{
enum class kind : unsigned;
}

namespace fp3d_compositor
{
// Native transient map feedback, copied before the covered 2D pass clears it.
struct map_overlay {
    tripoint_abs_ms position;
    std::string id;
    int rotation = 0;
    std::string text;
    int color = 0;
    int screen_rise = 0;
    bool player_feedback = false;
};
void clear_map_overlays();
void add_map_overlay( map_overlay overlay );
const std::vector<map_overlay> &map_overlays();
bool requested();
bool view_3d();
bool world_projectile_animations( bool continuous = false );
void draw_tile_tracers();
void clear_tile_tracers();
void queue_world_projectile( std::vector<tripoint_abs_ms> path, fp3d_projectile_fx::kind type,
                             bool continuous = false );
bool default_view_3d();
bool default_modern_controls( bool three_d );
void apply_modes( bool three_d, bool modern );
// Switch the rendered world without changing control bindings or camera preference.
bool toggle_render_mode();
// Exercise the legacy three presets in renderer regression checks.
void cycle_mode();
fp3d_input::mode controls();
// The 3D camera type is its own axis, independent of "3D rendering is on".
// F6 cycles first person, overhead, and third person inside the 3D world.
bool overhead();
bool preferred_overhead();
fp3d_camera::view_mode preferred_camera();
void set_camera_mode( fp3d_camera::view_mode mode );
void toggle_camera();
// Save the current view and retain its camera when a 2D startup preference applies.
std::string saved_view_mode();
void restore_view_mode( const std::string &mode );
void apply_world_entry_preferences();
// Modern movement follows the active camera heading, including overhead orbit.
float movement_heading();
bool player_on_screen( std::uint64_t entity );
float aim_camera_pitch();
void set_realtime_player_position( double x, double y, int z,
                                   const std::array<float, 2> &direction, bool running, bool crouching );
void set_realtime_scene_time( std::uint64_t tick, double fraction, bool reset );
void clear_realtime_player_position();
void set_realtime_aim_steadiness( std::optional<float> value, bool weapon_raised );
// Read-only presentation state of the overhead camera (HUD and regression
// tests). Never a perception input.
float overhead_azimuth();
float overhead_distance();
// The native tile under the mouse cursor inside the 3D world viewport. Only
// natively visible, non-facade cells on the avatar's own storey qualify.
std::optional<tripoint_abs_ms> pointer_tile();
std::optional<tripoint_abs_ms> pointer_monster( bool fresh = false );
bool world_pointer_input();
bool overhead_tile_visible( const tripoint_abs_ms &position );
// Overhead right-click: the 3D profile binds the right button to aiming, so the
// native secondary-select binding can never arrive. The compositor owns the
// click and hands the world dispatcher one plain "SEC_SELECT" request instead,
// which then opens the ordinary modern 2D dropdown on the picked tile.
bool peer_secondary_held();
bool peer_secondary_click();
bool take_secondary_select( point *mouse = nullptr );
std::optional<fp3d_targeting::target> take_secondary_select_target();
std::optional<fp3d_targeting::target> overhead_context_target();
std::optional<fp3d_targeting::target> cursor_context_target();
bool modern_overhead_context();
bool has_time_controls();
bool vehicle_status_popup_open();
void set_vehicle_status_popup( bool open );
void draw_context_highlights();
bool submit_hud_command( fp3d_hud::command command );
std::optional<fp3d_hud::command> take_hud_command();
std::string pending_hud_input();
bool modern_2d_input();
bool right_camera_dragging();
void set_curtain_peek( std::optional<tripoint_abs_ms> window, const point &direction = point::zero );
bool modern_2d_world();
bool modern_2d_overlay_open();
bool context_dropdown_open();
// Shared modern interfaces, independent of 3D scene capture and movement controls.
bool survival_menu_available();
// UI style is independent of the selected control/view mode.
bool uses_hud();
void publish_hud( fp3d_hud::data hud );
// True only while the 3D view is allowed to render, including its first frame.
bool active();
void attach( SDL_Renderer *renderer, SDL_Window *window );
void start_iris_world_loading();
void finish_iris_world_loading();
bool iris_load_overlay_visible();
bool process_event( const SDL_Event &event );
bool captures_game_input();
// Text composition belongs only to an active field in the modern panel.
bool menu_text_input();
// The opaque 3D scene replaces this exact native map viewport.
bool covers_map( const tripoint_abs_ms &center );
float heading();
void set_blueprint( std::optional<fp3d_scene::blueprint> preview );
struct pickup_highlight {
    enum class kind { furniture, vehicle, item };
    kind type;
    tripoint_abs_ms tile;
    std::string id;
    std::string variant;
    bool operator==( const pickup_highlight &other ) const {
        return type == other.type && tile == other.tile && id == other.id && variant == other.variant;
    }
};
void set_pickup_highlight( std::optional<pickup_highlight> source );
bool turn_based();
bool needs_separate_ui_overlay();
bool panel_input_active();
bool realtime_panel_active();
// Keeps gameplay HUD visible under a live native dialog without enabling world clicks.
class scoped_native_modal_hud
{
    public:
        explicit scoped_native_modal_hud( bool enable );
        ~scoped_native_modal_hud();
        scoped_native_modal_hud( const scoped_native_modal_hud & ) = delete;
        scoped_native_modal_hud &operator=( const scoped_native_modal_hud & ) = delete;

    private:
        bool previous;
        std::string restore;
};
bool native_modal_hud_active();
void panel_pointer_input();
std::vector<std::string> hud_lines();
struct player_preview_frame {
    SDL_Texture *image = nullptr;
    std::string error;
    std::optional<fp3d_player_model::model_features> features = std::nullopt;
};
player_preview_frame player_model_preview( int edge, fp3d_player_model::player_action action,
        float heading, float zoom,
        std::optional<fp3d_player_model::activity_action> activity = std::nullopt );
void reload_player_model( bool populate_disk = false );
// Borrowed until the next HUD/scene publication or compositor reset.
const fp3d_hud::data &hud_data();
const std::vector<fp3d_hud::data::message_entry> &target_details( std::string *icon = nullptr );
bool interaction_available();
std::string interaction_prompt();
bool draw_menu_background( int x, int y, int width, int height );
std::array<int, 4> viewport_pixels();
SDL_Texture_Ptr copy_view();
std::optional<fp3d_targeting::target> interaction_target();
// Resolve the center reticle to a ranged aim point for turn-based and real-time play.
// Interaction targets use a separate reach check.
std::optional<tripoint_abs_ms> firing_target( int range );
void set_viewport( int x, int y, int width, int height, int display_width, int display_height );
void set_input_context( const std::string &category );
void publish( fp3d_snapshot::scene_snapshot scene );
void invalidate_horizons_region( const tripoint_abs_ms &position );
void publish_camera( avatar &you, const map &here, bool cut_overhead );
// Explicit native GPU migration QA; never changes the normal render mode.
bool gpu_world_qa_requested();
void capture_gpu_world_qa( avatar &you, const map &here );
void gpu_world_qa_after_present( bool presented );
bool world_presentation_paced();
bool queue_world_turn_redraw();
bool consume_world_turn_redraw();
// SDL presentation adapter: false means the native forced-redraw path owns it.
bool request_world_turn_present();
unsigned presentation_interval( unsigned fallback );
void gpu_world_qa_capture_composite();
void begin_action();
void melee_swing();
bool character_actions_available();
void player_activity_started( fp3d_player_model::activity_action action,
                              std::optional<tripoint_abs_ms> target = std::nullopt );
void player_water_poured( const item &liquid, const tripoint_bub_ms &point );
void set_player_dialogue_target( std::optional<tripoint_abs_ms> target );
void player_dialogue_replied();
bool player_dialogue_view();
void set_player_panel_pose( bool thinking, std::optional<tripoint_abs_ms> search_target = std::nullopt,
                            bool cargo = false );
bool player_panel_view();
void player_pickup_finished( const tripoint_abs_ms &target, bool cargo );
void player_place_finished( const tripoint_abs_ms &target, bool cargo );
struct hit_feedback {
    int damage = 0;
    int hp = 0;
    int maximum = 0;
    float progress = 0;
};
// Read-only rendering feedback from damage actually resolved by native combat.
void record_hit( const tripoint_abs_ms &position, int damage, int hp, int maximum );
float hit_flash( const tripoint_abs_ms &position );
std::optional<hit_feedback> latest_hit();
void movement_finished( const tripoint_abs_ms &before, const tripoint_abs_ms &after,
                        const tripoint_rel_ms &expected );
void notify_player_step( const tripoint_abs_ms &before, const tripoint_abs_ms &after,
                         bool running, bool crouching );
void notify_player_death();
bool advance_room_death();
void cancel_player_death();
bool tick();
void compose();
void release();
} // namespace fp3d_compositor
#endif
#endif // CATA_SRC_FP3D_COMPOSITOR_H
