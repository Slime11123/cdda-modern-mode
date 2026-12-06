#pragma once
#ifndef CATA_SRC_FP3D_SHADERPACKS_H
#define CATA_SRC_FP3D_SHADERPACKS_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include "fp3d_iris_layout.h"
#include "fp3d_iris_properties.h"
namespace fp3d_iris { struct pack_source; struct shader_configuration; }
struct SDL_GPUDevice;
namespace fp3d_shaderpacks
{
struct entry {
    std::string id;
    std::string title;
    std::string note;
    bool compatible = false;
};
std::string directory();
bool open_folder();
std::vector<entry> scan( std::string *scan_error = nullptr );
// Refresh the selected pack before the next world frame.
void request_reload();
std::string selected();
struct iris_selection {
    std::uint64_t revision;
    std::shared_ptr<const fp3d_iris::pack_source> source;
    bool want_dh = false;
};
iris_selection selected_iris_pack();
bool apply_iris_configuration( const fp3d_iris::shader_configuration &configuration );
inline bool is_iris_terrain_program( std::string_view name )
{
    return name == "gbuffers_terrain" || name == "gbuffers_terrain_solid" ||
           name == "gbuffers_terrain_cutout";
}
inline bool is_iris_model_program( std::string_view name )
{
    return name == "gbuffers_basic" || name == "gbuffers_block" || name == "gbuffers_entities";
}

inline bool is_iris_hand_program( std::string_view name )
{
    return name == "gbuffers_hand" || name == "gbuffers_hand_water";
}

inline bool is_iris_shadow_program( std::string_view name )
{
    return name == "shadow" || name == "shadow_solid" || name == "shadow_cutout" ||
           name == "shadow_water" || name == "shadow_entities" || name == "shadow_block";
}

enum class iris_shadow_caster { unclassified, terrain, water, glass, entity, block };

struct iris_compiled_stage {
    std::string program;
    std::string stage;
    std::filesystem::path bytecode;
    std::string cache_key;
    fp3d_iris::shader_layout layout;
};
enum class iris_texture_format { rgba8, r8, rgba16f };

struct iris_sampled_texture {
    unsigned width = 0;
    unsigned height = 0;
    unsigned depth = 1;
    bool volume = false;
    iris_texture_format format = iris_texture_format::rgba8;
    std::vector<std::uint8_t> bytes;
    fp3d_iris::texture_sampling sampling{ false, true };
};

struct iris_native_sky {
    bool background = true;
    bool clouds = true;
    bool sun = true;
    bool moon = true;
};

struct iris_compile_state {
    std::uint64_t revision = 0;
    bool running = false;
    std::vector<iris_compiled_stage> stages;
    std::vector<std::string> diagnostics;
    fp3d_iris::pack_properties properties{};
    std::map<std::string, iris_sampled_texture> textures{};
    std::map<std::string, std::map<std::string, std::string>> texture_bindings{};
    std::map<unsigned, std::string> storage_initializers{};
    std::vector<std::string> water_diagnostics{};
    std::vector<std::string> unused_minecraft_programs{};
    std::vector<std::string> inactive_graphics_programs{};
    std::map<std::string, std::string> graphics_fallbacks{};
    iris_native_sky native_sky{};
    bool needs_eye_brightness = false;
    bool missing_required_features = false;
    bool dh_terrain_detected = false;
    bool dh_water_detected = false;
    bool dh_shadow_detected = false;
    bool dh_declarations_invalid = false;
    bool dh_variant = false;
    std::string dh_fallback;
    std::vector<std::string> unavailable_optional_features{};
    bool verified_opaque_camera_coverage = false;
};
void set_iris_gpu_device( SDL_GPUDevice *device );
const iris_compile_state &poll_iris_compilation();
enum class iris_load_phase { off, compiling, gpu_setup, ready, failed };
struct iris_load_progress {
    iris_load_phase phase = iris_load_phase::off;
    size_t completed = 0;
    size_t total = 0;
    std::string error;
};
iris_load_progress loading_progress();
std::string loading_label( const iris_load_progress &progress );
void fail_iris_load( const std::string &error );
bool iris_gpu_frame_active();
void report_dh_frame( std::uint64_t revision, const std::array<unsigned, 3> &draws,
                      bool depth_recorded, bool depth_sampled );
void request_ordinary_iris_after_dh_failure( std::uint64_t revision, std::string_view error );
void report_iris_gpu_frame( std::uint64_t revision, bool used_iris, std::string_view error = {} );
void stop_iris_compilation();
bool choose( const std::string &id );
float screen_brightness();
std::string status();
} // namespace fp3d_shaderpacks
#endif
#endif
