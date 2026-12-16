#pragma once
#ifndef CATA_SRC_FP3D_REGRESSION_H
#define CATA_SRC_FP3D_REGRESSION_H
#include <cstddef>
#include <cstdint>
#include <memory>
struct SDL_Renderer;
struct SDL_GPUDevice;
struct SDL_GPUFence;
struct SDL_GPUTransferBuffer;
namespace realtime
{
struct frame_update;
}
namespace fp3d_snapshot
{
struct scene_snapshot;
}
namespace fp3d_regression
{
// Default-off QA timing; observes native stages without driving the world.
class turn_probe
{
    public:
        explicit turn_probe( const char *initial_stage = "setup" );
        ~turn_probe();
        void stage( const char *name );
    private:
        unsigned long long started = 0;
        const char *current = "setup";
};
// Explicitly enabled only for an isolated interactive QA run.
void tick();
// Loading redraws are not a playable action boundary.
void action_boundary();
bool vehicle_fixture_ready();
// Native dispatch ID, independent of calendar::turn (several actions may share it).
void action_started();
// After native world/body/weather updates, before the next action redraw.
void native_turn_finished();
void realtime_world_ready();
bool sampling_realtime_frames();
void realtime_frame_finished( const realtime::frame_update &update, std::size_t active_monsters,
                              std::uint64_t tick, bool live_menu );
// Opt-in QA sampling of actual presents and native snapshot costs.
void presented( SDL_Renderer *renderer );
void iris_loading_progress_drawn( SDL_Renderer *renderer, std::size_t completed, std::size_t total );
bool iris_water_qa_sampling();
bool iris_water_qa_depth_requested();
void iris_water_qa_save_depth( SDL_GPUDevice *device, SDL_GPUFence *fence,
                              SDL_GPUTransferBuffer *buffer, std::uint32_t width, std::uint32_t height );
void iris_water_qa_submitted( const fp3d_snapshot::scene_snapshot &scene, int eye_in_water,
                              unsigned water_instances, float eye_height, bool overhead,
                              unsigned weather_quads, bool pack_weather );
void iris_water_qa_native_submitted( bool overhead );
void iris_water_qa_capture( SDL_Renderer *renderer );
const char *iris_feature_qa_directory();
void iris_feature_qa_disable_lights();
void snapshot_captured( double milliseconds );
void snapshot_costs( double detail_ms, double distant_ms, double perception_ms, double cells_ms );
// Full capture cost including connect_stairs() and the weather column sort, and
// that tail alone. snapshot_costs() stays the inner breakdown.
void snapshot_full_capture( double full_ms, double tail_ms );
// Whole prepare_view(): its phases, and how many extra storeys it prepared.
void prepare_costs( double total_ms, double player_layer_ms, double extra_layers_ms,
                    double visibility_ms, int extra_layer_calls );
// One published snapshot generation, and the per-generation materials pass.
void publish_called();
void observe_scene_changes( const fp3d_snapshot::scene_snapshot &scene, unsigned atlas,
                            std::uint64_t lighting_revision );
void material_prepare( double milliseconds );
// One scene::draw() pass: its CPU time and the incremental work it had to do.
void scene_draw( double cpu_ms, int indexed_cells, int chunks, int rebuilt, int landscape_chunks,
                 int landscape_rebuilt );
// Building-geometry detail of one scene::draw(): the static index/regroup block,
// the chunk signature and display-list pass, and why chunk lists were discarded
// (forced by a new geometry generation versus a changed chunk signature).
void scene_geometry( double index_ms, double chunk_pass_ms, int forced_rebuilds,
                     int changed_rebuilds, int visible_vehicles );
// One named slice of an overlay pass (a HUD panel, the entry overlay), reported
// as stage_<name> so a per-frame overlay cost can be attributed. Sampled only
// while FRAME_SELFTEST is on.
void stage_sample( const char *name, double milliseconds );
// CPU-side upload and capacity counters for accepted native submissions.
struct gpu_buffer_frame {
    std::uint64_t resident_upload_bytes = 0;
    std::uint64_t dynamic_upload_bytes = 0;
    unsigned instance_upload_bytes = 0;
    unsigned resident_instance_upload_bytes = 0;
    unsigned command_upload_bytes = 0;
    unsigned upload_copies = 0;
    std::uint64_t resident_buffer_capacity = 0;
    unsigned resident_instance_capacity = 0;
    std::uint64_t frame_slot_buffer_capacity = 0;
    unsigned instances = 0;
    unsigned indirect_commands = 0;
    unsigned pbr_upload_bytes = 0;
    unsigned compute_batches = 0;
    unsigned compute_upload_bytes = 0;
    bool compute_input_reused = false;
    bool compute_dispatch_reused = false;
    unsigned light_compute_groups = 0;
    unsigned light_compute_upload_bytes = 0;
    unsigned light_vertex_upload_bytes = 0;
    bool light_dispatch_reused = false;
    unsigned occlusion_candidates = 0;
    unsigned resident_page_upload_bytes = 0;
    unsigned resident_instance_merged_gap_bytes = 0;
    unsigned resident_packed_instances = 0;
    unsigned camera_visible_chunks = 0;
    unsigned camera_occluded_chunks = 0;
    unsigned model_cache_hits = 0;
    unsigned model_cache_misses = 0;
    unsigned static_draw_hits = 0;
    unsigned static_draw_builds = 0;
    double mesh_stage_cpu_ms = 0;
    double copy_record_cpu_ms = 0;
    unsigned direct_draw_calls = 0;
    unsigned indirect_draw_calls = 0;
    std::uint64_t recorded_indirect_commands = 0;
};
class draw_probe;
bool sampling_gpu_buffers();
void sample_gpu_buffers( const gpu_buffer_frame &frame );
void sample_model_upload( unsigned bytes, unsigned budget, double cpu_ms );
struct gpu_time_batch;
void sample_world_submission( draw_probe &draws, std::shared_ptr<gpu_time_batch> batch );
}
#endif
