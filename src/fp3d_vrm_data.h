#pragma once
#ifndef CATA_SRC_FP3D_VRM_DATA_H
#define CATA_SRC_FP3D_VRM_DATA_H

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace fp3d_vrm
{

using vec2 = std::array<float, 2>;
using vec3 = std::array<float, 3>;
using vec4 = std::array<float, 4>;
using matrix4 = std::array<float, 16>;
constexpr unsigned uv_sets = 4;
constexpr unsigned joint_weights = 8;
constexpr matrix4 identity_matrix{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

enum class format_version : std::uint8_t { unknown, vrm0, vrm1, pmx20, pmx21 };
enum class alpha_mode : std::uint8_t { opaque, mask, blend };
enum class outline_mode : std::uint8_t { none, world, screen };

struct vertex {
    vec3 position{};
    vec3 normal{};
    vec4 tangent{ 1, 0, 0, 1 };
    std::array<vec2, uv_sets> uv{};
    vec4 color{ 1, 1, 1, 1 };
    std::array<std::uint16_t, joint_weights> joints{};
    std::array<float, joint_weights> weights{};
    std::uint32_t pmx_skin_mode = 0;
    vec3 sdef_center{};
    vec3 sdef_half_delta{};
};

struct morph_target {
    std::vector<vec3> positions;
    std::vector<vec3> normals;
    std::vector<vec3> tangents;
};

struct sparse_vertex_morph {
    std::uint32_t vertex;
    std::uint32_t weight;
    vec3 position{};
    vec2 uv{};
    std::uint32_t uv_channel = 0;
};

struct primitive {
    std::vector<vertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<morph_target> morphs;
    std::vector<sparse_vertex_morph> sparse_morphs;
    std::optional<std::uint32_t> material;
    bool normals = false;
    bool tangents = false;
    bool skinned = false;
};

struct mesh {
    std::vector<primitive> primitives;
    std::vector<float> weights;
    std::vector<std::string> morph_names;
};

struct skin {
    std::vector<std::uint32_t> joints;
    std::vector<matrix4> inverse_bind;
    std::optional<std::uint32_t> skeleton;
};

struct image_rgba {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgba;
};

struct texture_sampler {
    int min_filter = 9987;
    int mag_filter = 9729;
    int wrap_s = 10497;
    int wrap_t = 10497;
};

struct texture {
    std::uint32_t image = 0;
    texture_sampler sampler;
};

struct texture_binding {
    std::optional<std::uint32_t> texture;
    unsigned tex_coord = 0;
    vec2 offset{};
    vec2 scale{ 1, 1 };
    float rotation = 0;
    float strength = 1;
};

struct toon_material {
    vec3 shade_color{};
    texture_binding shade_texture;
    float shading_shift = 0;
    texture_binding shading_shift_texture;
    float shading_toony = .9f;
    float gi_equalization = .9f;
    vec3 matcap_factor{ 1, 1, 1 };
    texture_binding matcap_texture;
    vec3 rim_color{};
    texture_binding rim_texture;
    float rim_lighting_mix = 1;
    float rim_fresnel_power = 5;
    float rim_lift = 0;
    outline_mode outline = outline_mode::none;
    float outline_width = 0;
    texture_binding outline_width_texture;
    vec3 outline_color{};
    float outline_lighting_mix = 1;
    texture_binding uv_animation_mask;
    vec2 uv_scroll{};
    float uv_rotation = 0;
    std::optional<float> legacy_outline_distance;
};

struct material {
    std::string name;
    vec4 base_color{ 1, 1, 1, 1 };
    vec3 emissive{};
    float emissive_strength = 1;
    float metallic = 1;
    float roughness = 1;
    float alpha_cutoff = .5f;
    alpha_mode alpha = alpha_mode::opaque;
    bool two_sided = false;
    bool cull_front = false;
    bool transparent_depth_write = false;
    int render_queue_offset = 0;
    bool unlit = false;
    texture_binding base;
    texture_binding normal;
    texture_binding emission;
    texture_binding metallic_roughness;
    texture_binding occlusion;
    std::optional<toon_material> toon;
    bool pmx = false;
    std::uint8_t sphere_mode = 0;
};

struct morph_bind {
    std::uint32_t node;
    std::uint32_t target;
    float weight;
};

struct color_bind {
    std::uint32_t material;
    std::string property;
    vec4 target;
};

struct uv_bind {
    std::uint32_t material;
    vec2 scale;
    vec2 offset;
};

enum class override_mode : std::uint8_t { none, block, blend };

struct expression {
    std::vector<morph_bind> morphs;
    std::vector<color_bind> colors;
    std::vector<uv_bind> texture_transforms;
    bool binary = false;
    override_mode blink = override_mode::none;
    override_mode look_at = override_mode::none;
    override_mode mouth = override_mode::none;
};

struct angle_range {
    float input_max = 90;
    float output_scale = 10;
    // VRM 0.x may also specify a piecewise cubic response curve.
    std::vector<float> curve;
};

struct look_at {
    bool use_expressions = false;
    vec3 head_offset{};
    angle_range horizontal_inner;
    angle_range horizontal_outer;
    angle_range vertical_up;
    angle_range vertical_down;
    std::optional<std::uint32_t> anchor;
};

struct collider {
    std::uint32_t node;
    vec3 offset;
    float radius;
    std::optional<vec3> tail;
};

struct spring_joint {
    std::uint32_t node;
    float hit_radius;
    float stiffness;
    float gravity_power;
    vec3 gravity_direction;
    float drag;
};

struct spring {
    std::vector<spring_joint> joints;
    std::vector<std::uint32_t> colliders;
    std::optional<std::uint32_t> center;
    bool legacy_leaf = false;
};

enum class constraint_kind : std::uint8_t { roll, aim, rotation };

struct constraint {
    std::uint32_t destination;
    std::uint32_t source;
    constraint_kind kind;
    vec3 axis;
    float weight;
};

struct model_metadata {
    std::string name;
    std::string version;
    std::vector<std::string> authors;
    std::map<std::string, std::string, std::less<>> license;
};

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_DATA_H
