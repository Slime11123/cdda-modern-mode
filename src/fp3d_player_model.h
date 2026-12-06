#pragma once
#ifndef CATA_SRC_FP3D_PLAYER_MODEL_H
#define CATA_SRC_FP3D_PLAYER_MODEL_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "fp3d_vrm_data.h"

namespace mmd
{
struct PmxModel;
}

namespace fp3d_mmd
{
struct rig_description;
}

namespace fp3d_player_model
{

using fp3d_vrm::collider;
using fp3d_vrm::constraint;
using fp3d_vrm::expression;
using fp3d_vrm::format_version;
using fp3d_vrm::image_rgba;
using fp3d_vrm::look_at;
using fp3d_vrm::material;
using fp3d_vrm::matrix4;
using fp3d_vrm::mesh;
using fp3d_vrm::model_metadata;
using fp3d_vrm::skin;
using fp3d_vrm::spring;
using fp3d_vrm::texture;
using fp3d_vrm::vec3;
using fp3d_vrm::vec4;

struct face_view {
    // Target relative to the avatar's feet, in east/up/south game axes.
    std::optional<vec3> target;
    bool auto_blink = true;
    bool eye_tracking = true;
    bool sleeping = false;
    float hurt = 0.f;
    float head_pitch = 0.f;
};

struct secondary_view {
    std::optional<std::array<int, 3>> tile;
    float heading = 0.f;
    bool springs_enabled = true;
    vec3 wind{};
    unsigned physics_quality = 2;
    bool relocated = false;
    // The avatar's interpolated position in absolute world tiles.
    std::optional<std::array<double, 2>> planar_position;
};

struct placement_frame {
    vec3 offset{};
    float heading = 0.f;
    bool relocated = false;
    std::optional<float> view_pitch;
    std::optional<float> swim_head_height;
    std::optional<float> driver_seat_height{};
};

struct model_features {
    bool humanoid = false;
    bool blink = false;
    bool look_at = false;
    bool secondary_motion = false;
};

struct node_transform {
    std::array<float, 3> translation{};
    std::array<float, 4> rotation{ 0.f, 0.f, 0.f, 1.f };
    std::array<float, 3> scale{ 1.f, 1.f, 1.f };

    bool operator==( const node_transform &other ) const {
        return translation == other.translation && rotation == other.rotation && scale == other.scale;
    }
};

struct model_node {
    std::optional<std::size_t> parent;
    node_transform rest_transform;
    std::string name;
    std::optional<matrix4> matrix;
    std::optional<std::uint32_t> mesh;
    std::optional<std::uint32_t> skin;
    std::vector<float> morph_weights;
};

// The loader owns this data until publication. Every live instance thereafter
// holds a const reference to the same allocation and owns its own pose.
struct model {
    std::string content_hash;
    format_version format = format_version::unknown;
    vec4 orientation_to_vrm1{ 0, 0, 0, 1 };
    model_metadata metadata;
    std::vector<model_node> nodes;
    std::vector<std::uint32_t> scene_roots;
    std::vector<std::uint32_t> node_order;
    std::vector<mesh> meshes;
    std::vector<skin> skins;
    std::vector<image_rgba> images;
    std::vector<texture> textures;
    std::vector<material> materials;
    std::map<std::string, std::uint32_t, std::less<>> humanoid;
    std::map<std::string, expression, std::less<>> expressions;
    std::optional<look_at> gaze;
    std::vector<collider> colliders;
    std::vector<spring> springs;
    std::vector<constraint> constraints;
    std::shared_ptr<const mmd::PmxModel> pmx;
    std::shared_ptr<const fp3d_mmd::rig_description> pmx_rig;
};

std::shared_ptr<const model> find_model_resource( const std::string &content_hash );
std::shared_ptr<const model> share_model_resource( model resource );

class instance
{
    public:
        explicit instance( std::shared_ptr<const model> resource );

        const std::shared_ptr<const model> &resource() const;
        const std::vector<node_transform> &pose() const;
        node_transform &local_transform( std::size_t node );
        void reset_pose();

    private:
        std::shared_ptr<const model> resource_;
        std::vector<node_transform> pose_;
};

// Selection and publication belong to the game thread. A loader may prepare a
// model independently and return its result with the original selection ID.
class model_manager
{
    public:
        using selection_id = std::uint64_t;
        using load_result = std::variant<model, std::string>;

        selection_id begin_selection();
        bool finish_selection( selection_id selection, load_result result );
        bool finish_selection( selection_id selection, std::shared_ptr<const model> resource );
        void use_tiles();

        instance *active();
        const instance *active() const;
        const std::string &load_error() const;

    private:
        selection_id next_selection_ = 0;
        std::optional<selection_id> pending_;
        std::optional<instance> active_;
        std::string load_error_;
};

} // namespace fp3d_player_model

#endif // CATA_SRC_FP3D_PLAYER_MODEL_H
