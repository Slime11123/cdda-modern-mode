#pragma once
#ifndef CATA_SRC_FP3D_IRIS_PACK_H
#define CATA_SRC_FP3D_IRIS_PACK_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "fp3d_iris_properties.h"

namespace fp3d_iris
{
enum class shader_stage { vertex, fragment, geometry, tess_control, tess_evaluation, compute };

struct pack_inventory {
    std::string error;
    // Path relative to the package root for ZIPs, or the folder being inspected.
    std::string shader_root;
    // All file paths relative to shader_root, including properties and assets.
    std::vector<std::string> files;
    // The key is a program path without the stage extension. Folder names are
    // preserved for dimension selection, which follows the inventory step.
    std::map<std::string, std::map<shader_stage, std::string>> programs;
};

pack_inventory inspect_pack( const std::filesystem::path &path );

struct pack_text {
    std::string error;
    std::map<std::string, std::string> files;
};

struct expanded_shader {
    std::string error;
    std::string source;
    // Index is the GLSL source-string number used by #line.
    std::vector<std::string> source_paths;
};

struct shader_option {
    std::string default_value;
    std::vector<std::string> values;
    std::string description;
    bool toggle = false;

    bool accepts( const std::string &value ) const;
};

struct shader_profile {
    std::map<std::string, std::string> values;
    std::map<std::string, bool> programs;
};

struct shader_configuration {
    std::string profile;
    std::map<std::string, std::string> overrides;

    bool operator==( const shader_configuration &other ) const {
        return profile == other.profile && overrides == other.overrides;
    }
};

struct shader_option_location {
    std::string name;
    size_t offset;
    size_t length;
};

struct shader_settings {
    std::map<std::string, shader_option> options;
    std::map<std::string, shader_profile> profiles;
    std::map<std::string, std::vector<shader_option_location>> locations;
    std::vector<std::string> diagnostics;
};

pack_text load_pack_text( const std::filesystem::path &path, const pack_inventory &inventory );
expanded_shader expand_includes( const pack_text &pack, const std::string &entry );
bool preserve_native_dh_vertex_positions( std::string &source );
bool use_native_dh_coverage( std::string &source );
bool align_native_dh_water_edges( std::string &source );

struct pack_source {
    std::filesystem::path path;
    pack_inventory inventory;
    pack_text text;
    pack_properties properties;
    std::string program_directory;
    std::vector<std::string> programs;
    std::string error;
    shader_settings settings;
    shader_configuration configuration;
    shader_profile effective_options;
    std::string configuration_warning;
};

bool read_pack_asset( const pack_source &pack, const std::string &name, std::string &data );

// CDDA world views resolve against the pack's Overworld programs.
pack_source prepare_pack_source( const std::filesystem::path &path );
shader_settings inspect_shader_settings( const pack_text &pack, const pack_properties &properties );
std::string shader_setting_label( const pack_properties &properties, std::string_view language,
                                  const std::string &key, const std::string &fallback );
// UI-only: do not modify the pack archive, preset values or compilation inputs.
bool shader_menu_item_hidden( const pack_source &pack, std::string_view item );
// Apply to a fresh pack source so declaration offsets refer to the original GLSL.
void configure_pack_source( pack_source &pack, shader_configuration configuration );

struct program_source_job {
    std::string name;
    std::map<shader_stage, std::string> stages;
    std::string error;
};

struct pack_compilation {
    pack_properties properties;
    std::vector<program_source_job> programs;
    std::string error;
};

struct distant_horizons_programs {
    bool terrain = false;
    bool water = false;
    bool shadow = false;
    bool macro = false;
    bool invalid = false;
};

distant_horizons_programs inspect_distant_horizons( const pack_source &pack,
        property_macros options );

// Options are resolved once per selection. Expand each job's stages on demand
// so active compiler jobs do not retain all expanded sources at once.
pack_compilation prepare_pack_compilation( const pack_source &pack, const property_macros &options );
} // namespace fp3d_iris
#endif
#endif
