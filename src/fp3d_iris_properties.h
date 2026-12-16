#pragma once
#ifndef CATA_SRC_FP3D_IRIS_PROPERTIES_H
#define CATA_SRC_FP3D_IRIS_PROPERTIES_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include <array>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "fp3d_iris_render_graph.h"

namespace fp3d_iris
{
struct pack_text;
using pack_buffer_flips = std::map<std::string, std::map<std::string, bool>>;

struct buffer_dimension {
    double value = 0;
    bool relative = false;
};

struct property_record {
    std::string key;
    std::string value;
    size_t line = 0;
    bool directive = false;
    bool conditional = false;
};

struct material_rule {
    int id = 0;
    std::vector<std::string> selectors;
    size_t line = 0;
    bool conditional = false;
};

struct custom_uniform_expression {
    std::string type;
    std::string expression;
    size_t line;
    bool variable;
};

struct custom_image {
    std::string sampler;
    std::string format;
    std::array<buffer_dimension, 3> extent;
    unsigned dimensions;
    bool clear;
};

struct storage_buffer_property {
    unsigned bytes;
    std::optional<std::array<double, 2>> scale;
    std::string initial_data;
};

inline constexpr std::string_view custom_image_prefix = "customImage/";
inline constexpr std::array<std::string_view, 8> color_buffer_aliases{
    "gcolor", "gdepth", "gnormal", "composite", "gaux1", "gaux2", "gaux3", "gaux4"
};

enum class shadow_culling { automatic, enabled, disabled, reversed };

struct shadow_limits {
    shadow_culling mode = shadow_culling::automatic;
    unsigned resolution = 1024;
    float protected_radius = 160.f;
    float render_distance = 0.f; // Zero leaves the existing projection unconstrained.

    bool protects( float player_distance_squared, float radius ) const {
        const float limit = protected_radius + radius;
        return mode == shadow_culling::reversed && player_distance_squared <= limit * limit;
    }
    bool beyond( float camera_distance_squared, float radius ) const {
        const float limit = render_distance + radius;
        return render_distance > 0.f && camera_distance_squared > limit * limit;
    }
};

struct shadow_participants {
    bool entities = true;
    bool block_entities = true;
    bool player = true;
};

struct pack_properties {
    std::string error;
    // Keep directive and property order for later macro preprocessing.
    std::map<std::string, std::vector<property_record>> documents;
    std::map<std::string, std::vector<std::string>> screens;
    std::map<std::string, int> screen_columns;
    std::map<std::string, std::vector<std::string>> profiles;
    std::map<std::string, std::vector<std::string>> dimensions;
    std::vector<std::string> required_features;
    std::vector<std::string> optional_features;
    // Present when inspected with resolved shader options. An absent program
    // is enabled by default.
    std::map<std::string, bool> program_enabled;
    bool dh_shadows = true;
    shadow_participants shadow_draws;
    shadow_limits shadow_bounds;
    std::map<std::string, custom_uniform_expression> uniform_expressions;
    pack_buffer_flips buffer_flips;
    std::map<std::string, std::vector<std::string>> blend_modes;
    std::string noise_texture;
    // Stage family, sampler, and sampler dimension -> declaration tokens.
    std::map<std::array<std::string, 3>, std::vector<std::string>> custom_textures;
    std::map<std::string, custom_image> custom_images;
    std::map<unsigned, storage_buffer_property> storage_buffers;
    std::map<std::string, graph_viewport> viewports;
    std::map<std::string, std::array<buffer_dimension, 2>> buffer_sizes;
    std::map<std::string, std::vector<material_rule>> materials;
    std::vector<std::string> sliders;
    std::map<std::string, std::map<std::string, std::string>> translations;
};

using property_macros = std::map<std::string, std::string>;

std::vector<property_record> parse_properties( std::string_view source );
pack_properties inspect_properties( const pack_text &pack, const property_macros *macros = nullptr );
// An empty directory means the shader root unless error is set.
std::string resolve_pack_dimension( const pack_properties &properties, std::string &error );
} // namespace fp3d_iris
#endif
#endif
