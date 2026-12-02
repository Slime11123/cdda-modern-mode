#include "fp3d_vrm_cache.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "fp3d_vrm_extensions.h"

namespace fp3d_vrm
{
namespace
{

template<typename T>
bool bounded( const std::optional<T> &value, const std::size_t size )
{
    return !value || *value < size;
}

bool valid_matrix( const matrix4 &matrix )
{
    return std::abs( matrix[3] ) < 1e-5f && std::abs( matrix[7] ) < 1e-5f &&
           std::abs( matrix[11] ) < 1e-5f && std::abs( matrix[15] - 1.f ) < 1e-5f;
}

bool valid_scene( const model &resource )
{
    if( resource.nodes.empty() || resource.nodes.size() > 4096 ||
        resource.node_order.size() != resource.nodes.size() || resource.scene_roots.empty() ) {
        return false;
    }
    std::vector<bool> visited( resource.nodes.size(), false );
    std::vector<unsigned> depth( resource.nodes.size(), 0 );
    for( const auto id : resource.node_order ) {
        if( id >= resource.nodes.size() || visited[id] ) {
            return false;
        }
        const auto &node = resource.nodes[id];
        if( !bounded( node.parent, resource.nodes.size() ) ||
            !bounded( node.mesh, resource.meshes.size() ) || !bounded( node.skin, resource.skins.size() ) ||
            ( node.matrix && !valid_matrix( *node.matrix ) ) || ( node.skin && !node.mesh ) ||
            ( !node.morph_weights.empty() && ( !node.mesh ||
              node.morph_weights.size() != resource.meshes[*node.mesh].weights.size() ) ) ) {
            return false;
        }
        const auto &rotation = node.rest_transform.rotation;
        if( std::abs( std::inner_product( rotation.begin(), rotation.end(), rotation.begin(), 0.f ) - 1 ) > .02f ) {
            return false;
        }
        if( node.parent ) {
            if( !visited[*node.parent] || depth[*node.parent] >= 256 ) {
                return false;
            }
            depth[id] = depth[*node.parent] + 1;
        }
        visited[id] = true;
    }
    std::fill( visited.begin(), visited.end(), false );
    for( const auto root : resource.scene_roots ) {
        if( root >= resource.nodes.size() || visited[root] || resource.nodes[root].parent ) {
            return false;
        }
        visited[root] = true;
    }
    return true;
}

bool valid_meshes( const model &resource )
{
    constexpr std::size_t vertex_limit = 600000;
    constexpr std::size_t index_limit = 3600000;
    constexpr std::size_t morph_limit = 4000000;
    if( resource.meshes.empty() || resource.meshes.size() > 1024 || resource.skins.size() > 64 ) {
        return false;
    }
    for( const auto &skin : resource.skins ) {
        if( skin.joints.empty() || skin.joints.size() > 512 || skin.inverse_bind.size() != skin.joints.size() ||
            !bounded( skin.skeleton, resource.nodes.size() ) ||
            std::any_of( skin.joints.begin(), skin.joints.end(), [&]( const std::uint32_t id ) {
            return id >= resource.nodes.size();
        } ) || !std::all_of( skin.inverse_bind.begin(), skin.inverse_bind.end(), valid_matrix ) ) {
            return false;
        }
    }
    struct mesh_size {
        std::size_t vertices = 0;
        std::size_t indices = 0;
        std::uint16_t largest_joint = 0;
        bool all_skinned = true;
    };
    std::vector<mesh_size> lengths( resource.meshes.size() );
    std::size_t vertex_remaining = vertex_limit;
    std::size_t index_remaining = index_limit;
    std::size_t morph_remaining = morph_limit;
    for( std::size_t i = 0; i < resource.meshes.size(); ++i ) {
        const auto &mesh = resource.meshes[i];
        auto &length = lengths[i];
        if( mesh.primitives.empty() || mesh.primitives.size() > 128 || mesh.weights.size() > 256 ||
            ( !mesh.morph_names.empty() && mesh.morph_names.size() != mesh.weights.size() ) ) {
            return false;
        }
        for( const auto &draw : mesh.primitives ) {
            const auto vertices = draw.vertices.size();
            if( vertices == 0 || vertices > vertex_remaining || draw.indices.size() > index_remaining ||
                draw.indices.empty() || draw.indices.size() % 3 != 0 ||
                draw.morphs.size() != mesh.weights.size() || draw.morphs.size() > morph_remaining / vertices ||
                !bounded( draw.material, resource.materials.size() ) ||
                std::any_of( draw.indices.begin(), draw.indices.end(), [&]( const std::uint32_t index ) {
                return index >= vertices;
            } ) ) {
                return false;
            }
            vertex_remaining -= vertices;
            index_remaining -= draw.indices.size();
            morph_remaining -= draw.morphs.size() * vertices;
            length.vertices += vertices;
            length.indices += draw.indices.size();
            length.all_skinned &= draw.skinned;
            if( draw.skinned ) {
                for( const auto &vertex : draw.vertices ) {
                    if( std::any_of( vertex.weights.begin(), vertex.weights.end(), []( const float weight ) {
                    return weight < 0 || weight > 1;
                } ) || std::abs( std::accumulate( vertex.weights.begin(), vertex.weights.end(), 0.f ) - 1 ) > .01f ) {
                        return false;
                    }
                    length.largest_joint = std::max( length.largest_joint,
                                                     *std::max_element( vertex.joints.begin(), vertex.joints.end() ) );
                }
            }
            for( const auto &morph : draw.morphs ) {
                if( ( !morph.positions.empty() && morph.positions.size() != vertices ) ||
                    ( !morph.normals.empty() && morph.normals.size() != vertices ) ||
                    ( !morph.tangents.empty() && morph.tangents.size() != vertices ) ) {
                    return false;
                }
            }
        }
    }
    std::size_t drawn_vertices = 0;
    std::size_t drawn_indices = 0;
    for( const auto &node : resource.nodes ) {
        if( node.mesh ) {
            const auto &length = lengths[*node.mesh];
            drawn_vertices += length.vertices;
            drawn_indices += length.indices;
            if( drawn_vertices > vertex_limit * 4 || drawn_indices > index_limit * 4 ||
                ( node.skin && ( !length.all_skinned ||
                  length.largest_joint >= resource.skins[*node.skin].joints.size() ) ) ) {
                return false;
            }
        }
    }
    return true;
}

bool valid_materials( const model &resource )
{
    if( resource.images.size() > 128 || resource.textures.size() > 256 || resource.materials.size() > 1024 ) {
        return false;
    }
    std::size_t image_budget = 256 * 1024 * 1024;
    for( const auto &image : resource.images ) {
        if( !image.width || !image.height || image.width > 4096 || image.height > 4096 ||
            image.rgba.size() != std::size_t( image.width ) * image.height * 4 || image.rgba.size() > image_budget ) {
            return false;
        }
        image_budget -= image.rgba.size();
    }
    for( const auto &texture : resource.textures ) {
        if( texture.image >= resource.images.size() ) {
            return false;
        }
    }
    const auto binding = [&]( const texture_binding &value ) {
        return bounded( value.texture, resource.textures.size() ) && value.tex_coord < uv_sets;
    };
    for( const auto &material : resource.materials ) {
        if( material.alpha > alpha_mode::blend || material.render_queue_offset < -9 ||
            material.render_queue_offset > 9 || !binding( material.base ) || !binding( material.normal ) ||
            !binding( material.emission ) || !binding( material.metallic_roughness ) ||
            !binding( material.occlusion ) ) {
            return false;
        }
        if( material.toon ) {
            const auto &toon = *material.toon;
            if( toon.outline > outline_mode::screen || toon.outline_width < 0 ||
                !binding( toon.shade_texture ) || !binding( toon.shading_shift_texture ) ||
                !binding( toon.matcap_texture ) || !binding( toon.rim_texture ) ||
                !binding( toon.outline_width_texture ) || !binding( toon.uv_animation_mask ) ) {
                return false;
            }
        }
    }
    return true;
}

bool valid_expressions( const model &resource )
{
    if( resource.humanoid.size() > 128 || resource.expressions.size() > 256 ) {
        return false;
    }
    for( const auto &[name, node] : resource.humanoid ) {
        if( name.size() > 4096 || node >= resource.nodes.size() ) {
            return false;
        }
    }
    validate_humanoid( resource );
    std::size_t bind_budget = 65536;
    for( const auto &[name, expression] : resource.expressions ) {
        const auto entries = expression.morphs.size() + expression.colors.size() +
                             expression.texture_transforms.size();
        if( name.size() > 4096 || entries > bind_budget || expression.blink > override_mode::blend ||
            expression.look_at > override_mode::blend || expression.mouth > override_mode::blend ) {
            return false;
        }
        bind_budget -= entries;
        for( const auto &bind : expression.morphs ) {
            if( bind.node >= resource.nodes.size() || bind.weight < 0 || bind.weight > 1 ||
                !resource.nodes[bind.node].mesh ||
                bind.target >= resource.meshes[*resource.nodes[bind.node].mesh].weights.size() ) {
                return false;
            }
        }
        for( const auto &bind : expression.colors ) {
            if( bind.material >= resource.materials.size() ) {
                return false;
            }
        }
        for( const auto &bind : expression.texture_transforms ) {
            if( bind.material >= resource.materials.size() ) {
                return false;
            }
        }
    }
    if( resource.gaze ) {
        const auto &gaze = *resource.gaze;
        if( !bounded( gaze.anchor, resource.nodes.size() ) ) {
            return false;
        }
        for( const auto *range : { &gaze.horizontal_inner, &gaze.horizontal_outer, &gaze.vertical_up,
                                   &gaze.vertical_down } ) {
            if( range->input_max < 0 || range->output_scale < 0 || range->curve.size() > 128 ||
                range->curve.size() % 4 != 0 ) {
                return false;
            }
        }
    }
    return true;
}

bool valid_secondary_motion( const model &resource )
{
    if( resource.colliders.size() > 512 || resource.springs.size() > 4096 ||
        resource.constraints.size() > resource.nodes.size() ) {
        return false;
    }
    for( const auto &collider : resource.colliders ) {
        if( collider.node >= resource.nodes.size() || collider.radius < 0 ) {
            return false;
        }
    }
    std::size_t joint_budget = 4096;
    for( const auto &spring : resource.springs ) {
        if( spring.joints.empty() || spring.joints.size() > joint_budget ||
            !bounded( spring.center, resource.nodes.size() ) || spring.colliders.size() > resource.colliders.size() ||
            std::any_of( spring.colliders.begin(), spring.colliders.end(), [&]( const std::uint32_t id ) {
            return id >= resource.colliders.size();
        } ) ) {
            return false;
        }
        joint_budget -= spring.joints.size();
        std::optional<std::uint32_t> previous;
        for( const auto &joint : spring.joints ) {
            if( joint.node >= resource.nodes.size() || joint.hit_radius < 0 || joint.stiffness < 0 ||
                joint.gravity_power < 0 || joint.drag < 0 || joint.drag > 1 ) {
                return false;
            }
            if( previous ) {
                auto parent = resource.nodes[joint.node].parent;
                while( parent && parent != previous ) {
                    parent = resource.nodes[*parent].parent;
                }
                if( !parent ) {
                    return false;
                }
            }
            previous = joint.node;
        }
    }
    std::vector<int> constraint_order( resource.nodes.size(), -1 );
    for( std::size_t i = 0; i < resource.constraints.size(); ++i ) {
        const auto &constraint = resource.constraints[i];
        if( constraint.source >= resource.nodes.size() || constraint.destination >= resource.nodes.size() ||
            constraint_order[constraint.destination] != -1 || constraint.kind > constraint_kind::rotation ||
            constraint.weight < 0 || constraint.weight > 1 ) {
            return false;
        }
        constraint_order[constraint.destination] = static_cast<int>( i );
    }
    for( std::size_t i = 0; i < resource.constraints.size(); ++i ) {
        if( constraint_order[resource.constraints[i].source] >= static_cast<int>( i ) ) {
            return false;
        }
    }
    return true;
}
} // namespace

bool valid_cached_model( const model &resource )
{
    const bool supported_orientation =
        ( resource.format == format_version::vrm0 && resource.orientation_to_vrm1 == vec4{ 0, 1, 0, 0 } ) ||
        ( resource.format == format_version::vrm1 && resource.orientation_to_vrm1 == vec4{ 0, 0, 0, 1 } );
    return supported_orientation &&
           valid_scene( resource ) && valid_meshes( resource ) && valid_materials( resource ) &&
           valid_expressions( resource ) && valid_secondary_motion( resource );
}

} // namespace fp3d_vrm
