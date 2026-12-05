#include "fp3d_vrm_loader.h"

#define CGLTF_IMPLEMENTATION
#include <cgltf/cgltf.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <new>
#include <numeric>
#include <stdexcept>
#include <utility>

#include "fp3d_iris_layout.h"
#include "fp3d_vrm_animation.h"
#include "fp3d_vrm_extensions.h"
#include "fp3d_vrm_glb.h"
#include "fp3d_vrm_pose.h"
#include "json.h"
#include "json_loader.h"

namespace fp3d_vrm
{
namespace
{

constexpr std::size_t parser_bytes = 128 * 1024 * 1024;
constexpr std::size_t image_bytes = 256 * 1024 * 1024;
constexpr std::size_t max_vertices = 600000;
constexpr std::size_t max_indices = 3600000;
constexpr std::size_t max_morph_vertices = 4000000;
constexpr std::size_t max_nodes = 4096;
constexpr std::size_t max_joints = 512;

void require( const bool valid, const char *error )
{
    if( !valid ) {
        throw std::runtime_error( error );
    }
}

struct alignas( std::max_align_t ) allocation_size {
    std::size_t bytes;
};

void *allocate( void *context, const cgltf_size size )
{
    auto &remaining = *static_cast<std::size_t *>( context );
    if( size > remaining || sizeof( allocation_size ) > remaining - size ) {
        return nullptr;
    }
    const auto bytes = size + sizeof( allocation_size );
    if( auto *memory = std::malloc( bytes ) ) {
        auto *result = new( memory ) allocation_size{ bytes };
        remaining -= bytes;
        return result + 1;
    }
    return nullptr;
}

void release_allocation( void *context, void *data )
{
    if( data ) {
        auto *allocation = static_cast<allocation_size *>( data ) - 1;
        *static_cast<std::size_t *>( context ) += allocation->bytes;
        std::free( allocation );
    }
}

bool valid_float( const float value )
{
    return std::isfinite( value ) && std::abs( value ) <= 1000000.f;
}

template<std::size_t N>
std::array<float, N> checked_array( const float *values )
{
    require( std::all_of( values, values + N, valid_float ), "Invalid or nonfinite VRM data" );
    std::array<float, N> result;
    std::copy_n( values, N, result.begin() );
    return result;
}

matrix4 checked_matrix( const float *values )
{
    auto result = checked_array<16>( values );
    require( std::abs( result[3] ) < 1e-5f && std::abs( result[7] ) < 1e-5f &&
             std::abs( result[11] ) < 1e-5f && std::abs( result[15] - 1.f ) < 1e-5f,
             "VRM node or inverse bind matrix is not affine" );
    return result;
}

template<typename T>
std::optional<std::uint32_t> optional_index( const T *first, const T *element )
{
    return element ? std::optional<std::uint32_t>( element - first ) : std::nullopt;
}

void check_region( const cgltf_buffer_view *view, const std::size_t offset, const std::size_t count,
                   const std::size_t stride, const std::size_t element, const std::size_t alignment )
{
    require( view && count > 0 && stride >= element && element > 0 && alignment > 0 &&
             offset <= view->size && element <= view->size - offset &&
             count - 1 <= ( view->size - offset - element ) / stride &&
             ( view->offset + offset ) % alignment == 0 && stride % alignment == 0,
             "VRM accessor exceeds its buffer view or has invalid alignment" );
}

void verify_glb_data( cgltf_data &data )
{
    require( data.buffers_count == 1 && data.buffers[0].uri == nullptr && data.bin &&
             data.buffers[0].size <= data.bin_size && data.bin_size - data.buffers[0].size <= 3,
             "VRM must contain one self-contained GLB binary buffer" );
    data.buffers[0].data = const_cast<void *>( data.bin );
    require( data.nodes_count > 0 && data.nodes_count <= max_nodes && data.meshes_count > 0 &&
             data.meshes_count <= 1024 && data.materials_count <= 1024 && data.skins_count <= 64 &&
             data.images_count <= 128 && data.textures_count <= 256 && data.buffer_views_count <= 32768 &&
             data.accessors_count <= 32768 && data.scenes_count <= 64,
             "VRM exceeds the supported scene object limits" );
    const std::string_view supported[] = { "VRM", "VRMC_vrm", "VRMC_materials_mtoon", "VRMC_springBone",
                                         "VRMC_node_constraint", "VRMC_materials_hdr_emissiveMultiplier",
                                         "KHR_materials_unlit", "KHR_texture_transform",
                                         "KHR_materials_emissive_strength", "KHR_mesh_quantization"
                                       };
    for( std::size_t i = 0; i < data.extensions_required_count; ++i ) {
        const std::string_view name = data.extensions_required[i];
        if( std::find( std::begin( supported ), std::end( supported ), name ) == std::end( supported ) ) {
            throw std::runtime_error( "Unsupported required glTF extension: " + std::string( name ) );
        }
    }
    for( std::size_t i = 0; i < data.buffer_views_count; ++i ) {
        const auto &view = data.buffer_views[i];
        require( view.buffer == data.buffers && view.offset <= data.buffers[0].size &&
                 view.size <= data.buffers[0].size - view.offset && !view.has_meshopt_compression,
                 "VRM buffer view exceeds the embedded buffer or uses unsupported compression" );
    }
    for( std::size_t i = 0; i < data.accessors_count; ++i ) {
        const auto &accessor = data.accessors[i];
        const auto element = cgltf_calc_size( accessor.type, accessor.component_type );
        const auto component = cgltf_component_size( accessor.component_type );
        require( accessor.count > 0 && accessor.count <= max_indices && element > 0 && component > 0,
                 "VRM accessor has an invalid type or element count" );
        if( accessor.buffer_view ) {
            check_region( accessor.buffer_view, accessor.offset, accessor.count, accessor.stride,
                          element, component );
        }
        if( accessor.is_sparse ) {
            const auto &sparse = accessor.sparse;
            require( sparse.count <= accessor.count &&
                     ( sparse.indices_component_type == cgltf_component_type_r_8u ||
                       sparse.indices_component_type == cgltf_component_type_r_16u ||
                       sparse.indices_component_type == cgltf_component_type_r_32u ),
                     "Invalid sparse VRM accessor" );
            const auto index_size = cgltf_component_size( sparse.indices_component_type );
            check_region( sparse.indices_buffer_view, sparse.indices_byte_offset, sparse.count,
                          index_size, index_size, index_size );
            check_region( sparse.values_buffer_view, sparse.values_byte_offset, sparse.count,
                          element, element, component );
        }
    }
    for( std::size_t i = 0; i < data.meshes_count; ++i ) {
        const auto &mesh = data.meshes[i];
        require( mesh.primitives_count > 0 && mesh.primitives_count <= 128,
                 "Invalid number of VRM mesh primitives" );
        for( std::size_t j = 0; j < mesh.primitives_count; ++j ) {
            const auto &primitive = mesh.primitives[j];
            require( !primitive.has_draco_mesh_compression && primitive.attributes_count <= 32 &&
                     primitive.targets_count <= 256 && primitive.mappings_count == 0,
                     "Unsupported VRM mesh compression, attributes or variants" );
            for( std::size_t k = 0; k < primitive.attributes_count; ++k ) {
                require( primitive.attributes[k].data, "Missing VRM vertex accessor" );
            }
            for( std::size_t t = 0; t < primitive.targets_count; ++t ) {
                const auto &target = primitive.targets[t];
                require( target.attributes_count <= 3, "Too many VRM morph attributes" );
                for( std::size_t k = 0; k < target.attributes_count; ++k ) {
                    require( target.attributes[k].data, "Missing VRM morph accessor" );
                }
            }
        }
    }
    for( std::size_t i = 0; i < data.skins_count; ++i ) {
        const auto &skin = data.skins[i];
        require( skin.joints_count > 0 && skin.joints_count <= max_joints &&
                 std::all_of( skin.joints, skin.joints + skin.joints_count,
        []( const cgltf_node * node ) { return node != nullptr; } ), "Invalid VRM joint palette" );
    }
    // Embedded glTF animations are not used by VRM. The shared animation
    // library is loaded separately and has its own validation.
    auto geometry = data;
    geometry.animations_count = 0;
    require( cgltf_validate( &geometry ) == cgltf_result_success, "Invalid glTF data in VRM model" );
}

std::vector<float> unpack( const cgltf_accessor &accessor )
{
    const auto components = cgltf_num_components( accessor.type );
    std::vector<float> values( accessor.count * components );
    cgltf_accessor base = accessor;
    base.is_sparse = false;
    require( cgltf_accessor_unpack_floats( &base, values.data(), values.size() ) == values.size(),
             "Could not decode VRM accessor" );
    if( accessor.is_sparse ) {
        const auto &sparse = accessor.sparse;
        cgltf_accessor indices{};
        indices.count = sparse.count;
        indices.type = cgltf_type_scalar;
        indices.component_type = sparse.indices_component_type;
        indices.buffer_view = sparse.indices_buffer_view;
        indices.offset = sparse.indices_byte_offset;
        indices.stride = cgltf_component_size( indices.component_type );
        base.count = sparse.count;
        base.buffer_view = sparse.values_buffer_view;
        base.offset = sparse.values_byte_offset;
        base.stride = cgltf_calc_size( base.type, base.component_type );
        std::size_t previous = 0;
        for( std::size_t row = 0; row < sparse.count; ++row ) {
            const std::size_t index = cgltf_accessor_read_index( &indices, row );
            require( index < accessor.count && ( row == 0 || index > previous ),
                     "Invalid VRM sparse accessor index" );
            require( cgltf_accessor_read_float( &base, row, values.data() + index * components,
                                              components ), "Could not decode sparse VRM value" );
            previous = index;
        }
    }
    return values;
}

template<std::size_t N>
std::vector<std::array<float, N>> unpack_arrays( const cgltf_accessor &accessor )
{
    require( cgltf_num_components( accessor.type ) == N, "Unexpected VRM accessor dimensions" );
    const auto values = unpack( accessor );
    std::vector<std::array<float, N>> result;
    result.reserve( accessor.count );
    for( std::size_t i = 0; i < accessor.count; ++i ) {
        result.push_back( checked_array<N>( values.data() + i * N ) );
    }
    return result;
}

texture_binding texture_info( const cgltf_texture *textures, const cgltf_texture_view &source )
{
    texture_binding result;
    if( !source.texture ) {
        return result;
    }
    const int uv = source.has_transform && source.transform.has_texcoord ? source.transform.texcoord :
                   source.texcoord;
    require( uv >= 0 && uv < static_cast<int>( uv_sets ) && valid_float( source.scale ),
             "VRM texture binding uses an unsupported UV set or scale" );
    result.texture = optional_index( textures, source.texture );
    result.tex_coord = uv;
    result.strength = source.scale;
    if( source.has_transform ) {
        require( valid_float( source.transform.rotation ), "Invalid VRM texture rotation" );
        result.offset = checked_array<2>( source.transform.offset );
        result.scale = checked_array<2>( source.transform.scale );
        result.rotation = source.transform.rotation;
    }
    return result;
}

void read_materials( model &result, const cgltf_data &data )
{
    std::vector<std::string_view> images;
    images.reserve( data.images_count );
    for( std::size_t i = 0; i < data.images_count; ++i ) {
        const auto &image = data.images[i];
        require( !image.uri && image.buffer_view && image.mime_type &&
                 ( std::string_view( image.mime_type ) == "image/png" ||
                   std::string_view( image.mime_type ) == "image/jpeg" ),
                 "VRM images must use embedded PNG/JPEG buffer views" );
        const auto bytes = reinterpret_cast<const char *>( cgltf_buffer_view_data( image.buffer_view ) );
        images.emplace_back( bytes, image.buffer_view->size );
    }
    result.images = decode_model_images( images, image_bytes );
    for( std::size_t i = 0; i < data.textures_count; ++i ) {
        const auto &source = data.textures[i];
        require( source.image, "VRM texture has no supported embedded image" );
        texture item;
        item.image = *optional_index( data.images, source.image );
        if( source.sampler ) {
            item.sampler = { source.sampler->min_filter ? source.sampler->min_filter : 9987,
                             source.sampler->mag_filter ? source.sampler->mag_filter : 9729,
                             source.sampler->wrap_s, source.sampler->wrap_t };
        }
        result.textures.push_back( item );
    }
    for( std::size_t i = 0; i < data.materials_count; ++i ) {
        const auto &source = data.materials[i];
        const auto &pbr = source.pbr_metallic_roughness;
        material item;
        if( source.name ) {
            item.name = source.name;
        }
        item.emissive = checked_array<3>( source.emissive_factor );
        item.emissive_strength = source.has_emissive_strength ? source.emissive_strength.emissive_strength : 1;
        item.alpha_cutoff = source.alpha_cutoff;
        item.alpha = source.alpha_mode == cgltf_alpha_mode_mask ? alpha_mode::mask :
                     source.alpha_mode == cgltf_alpha_mode_blend ? alpha_mode::blend : alpha_mode::opaque;
        item.two_sided = source.double_sided;
        item.unlit = source.unlit;
        if( source.has_pbr_metallic_roughness ) {
            item.base_color = checked_array<4>( pbr.base_color_factor );
            item.metallic = pbr.metallic_factor;
            item.roughness = pbr.roughness_factor;
            item.base = texture_info( data.textures, pbr.base_color_texture );
            item.metallic_roughness = texture_info( data.textures, pbr.metallic_roughness_texture );
        }
        require( valid_float( item.emissive_strength ) && valid_float( item.alpha_cutoff ) &&
                 valid_float( item.metallic ) && valid_float( item.roughness ), "Invalid VRM material scalar" );
        item.normal = texture_info( data.textures, source.normal_texture );
        item.emission = texture_info( data.textures, source.emissive_texture );
        item.occlusion = texture_info( data.textures, source.occlusion_texture );
        result.materials.push_back( std::move( item ) );
    }
}

std::vector<float> weights( const float *data, const std::size_t count )
{
    if( !count ) {
        return {};
    }
    require( data && count <= 256 && std::all_of( data, data + count, valid_float ),
             "Invalid VRM morph weights" );
    return { data, data + count };
}

void read_nodes_and_skins( model &result, const cgltf_data &data )
{
    result.nodes.resize( data.nodes_count );
    std::vector<std::uint32_t> roots;
    for( std::size_t i = 0; i < data.nodes_count; ++i ) {
        const auto &input = data.nodes[i];
        require( !input.has_mesh_gpu_instancing, "VRM node uses unsupported mesh instancing" );
        auto &node = result.nodes[i];
        node.parent = optional_index( data.nodes, input.parent );
        if( !node.parent ) {
            roots.push_back( i );
        }
        if( input.name ) {
            node.name = input.name;
        }
        if( input.has_matrix ) {
            require( !input.has_rotation && !input.has_scale && !input.has_translation,
                     "VRM node includes both matrix and TRS" );
            const auto matrix = checked_matrix( input.matrix );
            if( const auto decomposed = decompose_local_matrix( matrix ) ) {
                node.rest_transform = *decomposed;
            } else {
                node.matrix = matrix;
            }
        } else {
            node.rest_transform.translation = checked_array<3>( input.translation );
            node.rest_transform.rotation = checked_array<4>( input.rotation );
            node.rest_transform.scale = checked_array<3>( input.scale );
            auto &rotation = node.rest_transform.rotation;
            const float magnitude = std::sqrt( std::inner_product( rotation.begin(), rotation.end(),
                                               rotation.begin(), 0.f ) );
            require( magnitude > 1e-6f, "Invalid VRM node quaternion" );
            for( auto &part : rotation ) {
                part /= magnitude;
            }
        }
        node.mesh = optional_index( data.meshes, input.mesh );
        node.skin = optional_index( data.skins, input.skin );
        node.morph_weights = weights( input.weights, input.weights_count );
    }
    result.node_order = roots;
    std::vector<unsigned> depth( result.nodes.size(), 0 );
    for( std::size_t i = 0; i < result.node_order.size(); ++i ) {
        const auto index = result.node_order[i];
        const auto &node = data.nodes[index];
        require( result.node_order.size() <= data.nodes_count && depth[index] <= 256,
                 "VRM nodes form an invalid hierarchy" );
        for( std::size_t j = 0; j < node.children_count; ++j ) {
            const auto child = optional_index( data.nodes, node.children[j] );
            require( child && !depth[*child] && result.nodes[*child].parent == index,
                     "Invalid or repeated VRM child node" );
            depth[*child] = depth[index] + 1;
            result.node_order.push_back( *child );
        }
    }
    require( result.node_order.size() == data.nodes_count, "Cyclic VRM node hierarchy" );
    const auto *scene = data.scene ? data.scene : data.scenes_count ? &data.scenes[0] : nullptr;
    if( scene ) {
        std::vector<bool> seen_root( result.nodes.size() );
        for( std::size_t i = 0; i < scene->nodes_count; ++i ) {
            const auto root = optional_index( data.nodes, scene->nodes[i] );
            require( root && !result.nodes[*root].parent && !seen_root[*root],
                     "Invalid or repeated VRM scene root" );
            seen_root[*root] = true;
            result.scene_roots.push_back( *root );
        }
    } else {
        result.scene_roots = std::move( roots );
    }
    require( !result.scene_roots.empty(), "VRM has no scene roots" );
    for( std::size_t i = 0; i < data.skins_count; ++i ) {
        const auto &input = data.skins[i];
        skin item;
        item.skeleton = optional_index( data.nodes, input.skeleton );
        for( std::size_t j = 0; j < input.joints_count; ++j ) {
            item.joints.push_back( *optional_index( data.nodes, input.joints[j] ) );
        }
        if( input.inverse_bind_matrices ) {
            const auto &accessor = *input.inverse_bind_matrices;
            require( accessor.count == input.joints_count && accessor.type == cgltf_type_mat4 &&
                     accessor.component_type == cgltf_component_type_r_32f, "Invalid VRM inverse bind accessor" );
            const auto decoded = unpack( accessor );
            for( std::size_t j = 0; j < input.joints_count; ++j ) {
                item.inverse_bind.push_back( checked_matrix( decoded.data() + j * 16 ) );
            }
        } else {
            item.inverse_bind.resize( input.joints_count, identity_matrix );
        }
        result.skins.push_back( std::move( item ) );
    }
}

void read_vertices( primitive &draw, const cgltf_primitive &input )
{
    std::array<bool, joint_weights / 4> has_joints{};
    std::array<bool, joint_weights / 4> has_weights{};
    for( std::size_t i = 0; i < input.attributes_count; ++i ) {
        const auto &attribute = input.attributes[i];
        const auto &accessor = *attribute.data;
        const auto components = cgltf_num_components( accessor.type );
        const std::size_t set = static_cast<std::size_t>( attribute.index );
        switch( attribute.type ) {
            case cgltf_attribute_type_position:
            case cgltf_attribute_type_normal:
                require( components == 3, "VRM positions and normals must have three components" );
                break;
            case cgltf_attribute_type_texcoord:
                require( components == 2 && set < uv_sets, "Unsupported VRM texture coordinates" );
                break;
            case cgltf_attribute_type_color:
                // The material uses COLOR_0. Exporters can also preserve additional color layers.
                if( set != 0 ) {
                    continue;
                }
                require( components == 3 || components == 4, "Unsupported VRM vertex colors" );
                break;
            case cgltf_attribute_type_tangent:
                require( components == 4, "Invalid VRM tangents" );
                break;
            case cgltf_attribute_type_joints:
            case cgltf_attribute_type_weights:
                require( components == 4 && set < has_joints.size(), "Unsupported VRM skinning weights" );
                ( attribute.type == cgltf_attribute_type_joints ? has_joints : has_weights )[set] = true;
                break;
            default:
                continue;
        }
        auto values = unpack( accessor );
        require( std::all_of( values.begin(), values.end(), valid_float ), "Nonfinite VRM vertex attribute" );
        for( std::size_t row = 0; row < draw.vertices.size(); ++row ) {
            const auto *value = values.data() + row * components;
            auto &vertex = draw.vertices[row];
            switch( attribute.type ) {
                case cgltf_attribute_type_position:
                    std::copy_n( value, 3, vertex.position.begin() );
                    break;
                case cgltf_attribute_type_normal:
                    std::copy_n( value, 3, vertex.normal.begin() );
                    break;
                case cgltf_attribute_type_tangent:
                    std::copy_n( value, 4, vertex.tangent.begin() );
                    break;
                case cgltf_attribute_type_texcoord:
                    std::copy_n( value, 2, vertex.uv[set].begin() );
                    break;
                case cgltf_attribute_type_color:
                    std::copy_n( value, components, vertex.color.begin() );
                    break;
                case cgltf_attribute_type_joints:
                    for( std::size_t joint = 0; joint < 4; ++joint ) {
                        require( value[joint] >= 0 && value[joint] < max_joints &&
                                 std::floor( value[joint] ) == value[joint], "Invalid VRM vertex joint index" );
                        vertex.joints[set * 4 + joint] = value[joint];
                    }
                    break;
                case cgltf_attribute_type_weights:
                    std::copy_n( value, 4, vertex.weights.begin() + set * 4 );
                    break;
                default:
                    break;
            }
        }
        draw.normals |= attribute.type == cgltf_attribute_type_normal;
        draw.tangents |= attribute.type == cgltf_attribute_type_tangent;
    }
    require( has_joints == has_weights && ( !has_joints[1] || has_joints[0] ),
             "Missing VRM joint or weight attribute" );
    draw.skinned = has_joints[0];
    if( draw.skinned ) {
        for( auto &vertex : draw.vertices ) {
            require( std::all_of( vertex.weights.begin(), vertex.weights.end(),
            []( float weight ) { return weight >= 0.f && weight <= 1.f; } ), "Invalid VRM joint weight" );
            const float sum = std::accumulate( vertex.weights.begin(), vertex.weights.end(), 0.f );
            require( sum > 1e-6f, "VRM skinned vertex has no weight" );
            for( auto &weight : vertex.weights ) {
                weight /= sum;
            }
        }
    }
}

std::vector<std::uint32_t> read_indices( const cgltf_primitive &input, const std::size_t vertices,
                                        std::size_t &remaining )
{
    const std::size_t indices = input.indices ? input.indices->count : vertices;
    const bool triangles = input.type == cgltf_primitive_type_triangles;
    require( indices >= 3 && ( triangles ? indices % 3 == 0 :
                               input.type == cgltf_primitive_type_triangle_strip ||
                               input.type == cgltf_primitive_type_triangle_fan ), "Unsupported VRM primitive topology" );
    const auto output_count = triangles ? indices : ( indices - 2 ) * 3;
    require( output_count <= remaining, "VRM exceeds the triangle index limit" );
    remaining -= output_count;
    std::vector<std::uint32_t> source( indices );
    if( input.indices ) {
        const auto values = unpack( *input.indices );
        for( std::size_t i = 0; i < indices; ++i ) {
            require( values[i] >= 0 && values[i] < vertices && std::floor( values[i] ) == values[i],
                     "VRM triangle index is out of bounds" );
            source[i] = values[i];
        }
    } else {
        std::iota( source.begin(), source.end(), std::uint32_t{} );
    }
    if( triangles ) {
        return source;
    }
    std::vector<std::uint32_t> output;
    output.reserve( output_count );
    for( std::size_t i = 2; i < indices; ++i ) {
        if( input.type == cgltf_primitive_type_triangle_fan ) {
            output.insert( output.end(), { source[0], source[i - 1], source[i] } );
        } else if( i % 2 == 0 ) {
            output.insert( output.end(), { source[i - 2], source[i - 1], source[i] } );
        } else {
            output.insert( output.end(), { source[i - 1], source[i - 2], source[i] } );
        }
    }
    return output;
}

void read_meshes( model &result, const cgltf_data &data )
{
    struct mesh_limits {
        std::size_t vertices = 0;
        std::size_t indices = 0;
        std::uint16_t largest_joint = 0;
        bool all_skinned = true;
    };
    std::vector<mesh_limits> limits( data.meshes_count );
    auto remaining_vertices = max_vertices;
    auto remaining_indices = max_indices;
    auto remaining_morphs = max_morph_vertices;
    for( std::size_t i = 0; i < data.meshes_count; ++i ) {
        const auto &source = data.meshes[i];
        mesh item;
        item.weights = weights( source.weights, source.weights_count );
        item.weights.resize( source.primitives[0].targets_count, 0 );
        for( std::size_t target = 0; target < source.target_names_count; ++target ) {
            item.morph_names.emplace_back( source.target_names[target] ? source.target_names[target] : "" );
        }
        for( std::size_t j = 0; j < source.primitives_count; ++j ) {
            const auto &input = source.primitives[j];
            const auto *position = cgltf_find_accessor( &input, cgltf_attribute_type_position, 0 );
            require( position && position->count <= remaining_vertices, "Missing or oversized VRM geometry" );
            remaining_vertices -= position->count;
            primitive draw;
            draw.vertices.resize( position->count );
            draw.material = optional_index( data.materials, input.material );
            draw.indices = read_indices( input, position->count, remaining_indices );
            read_vertices( draw, input );
            auto &summary = limits[i];
            summary.vertices += draw.vertices.size();
            summary.indices += draw.indices.size();
            summary.all_skinned &= draw.skinned;
            if( draw.skinned ) {
                for( const auto &vertex : draw.vertices ) {
                    summary.largest_joint = std::max( summary.largest_joint,
                                                      *std::max_element( vertex.joints.begin(), vertex.joints.end() ) );
                }
            }
            for( std::size_t t = 0; t < input.targets_count; ++t ) {
                const auto &target = input.targets[t];
                require( position->count <= remaining_morphs, "VRM exceeds its morph target budget" );
                remaining_morphs -= position->count;
                morph_target morph;
                for( std::size_t a = 0; a < target.attributes_count; ++a ) {
                    const auto &attribute = target.attributes[a];
                    switch( attribute.type ) {
                        case cgltf_attribute_type_position:
                            morph.positions = unpack_arrays<3>( *attribute.data );
                            break;
                        case cgltf_attribute_type_normal:
                            morph.normals = unpack_arrays<3>( *attribute.data );
                            break;
                        case cgltf_attribute_type_tangent:
                            morph.tangents = unpack_arrays<3>( *attribute.data );
                            break;
                        default:
                            throw std::runtime_error( "Unsupported VRM morph attribute" );
                    }
                }
                draw.morphs.push_back( std::move( morph ) );
            }
            item.primitives.push_back( std::move( draw ) );
        }
        result.meshes.push_back( std::move( item ) );
    }
    std::size_t draw_vertices = 0;
    std::size_t draw_indices = 0;
    for( const auto &node : result.nodes ) {
        if( node.mesh ) {
            const auto &summary = limits[*node.mesh];
            draw_vertices += summary.vertices;
            draw_indices += summary.indices;
            require( draw_vertices <= max_vertices * 4 && draw_indices <= max_indices * 4,
                     "VRM exceeds the geometry budget after instancing" );
            if( node.skin ) {
                require( summary.all_skinned && summary.largest_joint < result.skins[*node.skin].joints.size(),
                         "VRM skin references an unweighted mesh or an invalid joint palette" );
            }
        }
    }
}
} // namespace

model load_model( const std::string_view bytes )
{
    const auto json_size = glb::checked_json_size( bytes, bytes.size() );
    auto json = std::string( bytes.substr( glb::json_offset, json_size ) );
    glb::check_json_depth( json );
    const auto document = json_loader::from_string( std::move( json ) ).get_object();
    document.allow_omitted_members();
    const auto extensions = document.get_object( "extensions" );
    extensions.allow_omitted_members();
    const bool legacy = extensions.has_object( "VRM" );
    const bool modern = extensions.has_object( "VRMC_vrm" );
    require( legacy != modern, "VRM file must declare one VRM model extension" );
    const auto vrm = extensions.get_object( legacy ? "VRM" : "VRMC_vrm" );
    vrm.allow_omitted_members();
    const auto version = vrm.get_string( "specVersion", "" );
    require( legacy ? version.compare( 0, 2, "0." ) == 0 : version == "1.0",
             "Unsupported VRM specification version" );

    std::size_t allocation_budget = parser_bytes;
    cgltf_options options{};
    options.type = cgltf_file_type_glb;
    options.memory = { allocate, release_allocation, &allocation_budget };
    cgltf_data *parsed = nullptr;
    const auto status = cgltf_parse( &options, bytes.data(), bytes.size(), &parsed );
    const std::unique_ptr<cgltf_data, decltype( &cgltf_free )> data( parsed, cgltf_free );
    require( status == cgltf_result_success && data && data->asset.version &&
             std::string_view( data->asset.version ) == "2.0", "Could not parse glTF 2.0 in VRM model" );
    verify_glb_data( *data );

    model result;
    result.format = legacy ? format_version::vrm0 : format_version::vrm1;
    read_nodes_and_skins( result, *data );
    read_meshes( result, *data );
    read_materials( result, *data );
    if( legacy ) {
        read_vrm0_extensions( result, document );
    } else {
        read_vrm1_extensions( result, document );
    }
    validate_humanoid( result );
    result.content_hash = fp3d_iris::cache_sha256( bytes );
    require( !result.content_hash.empty(), "Could not verify VRM content hash" );
    return result;
}

namespace
{

activity_animation_bank read_animation_bank( const std::string_view bytes,
        const std::string_view sha256, const fp3d_player_model::activity_clip_definition *first,
        const fp3d_player_model::activity_clip_definition *end )
{
    require( bytes.size() <= animation_bundle_bytes, "Bundled player animations exceed the size limit" );
    const auto json_size = glb::checked_json_size( bytes, bytes.size() );
    const auto digest = fp3d_iris::cache_sha256( bytes );
    require( digest == sha256, "Bundled player animation checksum does not match" );
    glb::check_json_depth( bytes.substr( glb::json_offset, json_size ) );

    std::size_t allocation_budget = 8 * 1024 * 1024;
    cgltf_options options{};
    options.type = cgltf_file_type_glb;
    options.memory = { allocate, release_allocation, &allocation_budget };
    cgltf_data *parsed = nullptr;
    const auto status = cgltf_parse( &options, bytes.data(), bytes.size(), &parsed );
    const std::unique_ptr<cgltf_data, decltype( &cgltf_free )> data( parsed, cgltf_free );
    require( status == cgltf_result_success && data && data->asset.version &&
             std::string_view( data->asset.version ) == "2.0", "Could not parse bundled glTF animations" );
    const auto clip_count = static_cast<std::size_t>( end - first );
    require( data->nodes_count > 1 && data->nodes_count <= 128 && data->meshes_count == 0 &&
             data->images_count == 0 && data->skins_count == 0 && data->extensions_required_count == 0 &&
             data->animations_count == clip_count, "Invalid bundled player animation rig" );
    require( data->buffers_count == 1 && !data->buffers[0].uri && data->bin &&
             data->buffers[0].size <= data->bin_size && data->bin_size - data->buffers[0].size <= 3,
             "Bundled player animations require one embedded buffer" );
    data->buffers[0].data = const_cast<void *>( data->bin );
    require( cgltf_validate( data.get() ) == cgltf_result_success, "Invalid bundled player animation storage" );

    activity_animation_bank result;
    result.content_hash = digest;
    read_nodes_and_skins( result.rig, *data );
    result.clips.resize( clip_count );
    for( std::size_t i = 0; i < data->animations_count; ++i ) {
        const auto &input = data->animations[i];
        require( input.name && input.channels_count > 1 && input.channels_count <= data->nodes_count * 2,
                 "Invalid bundled player animation channels" );
        const auto definition = std::find_if( first, end, [&]( const auto &clip ) {
            return clip.name == input.name;
        } );
        require( definition != end, "Unknown bundled player animation" );
        const auto index = static_cast<std::size_t>( definition - first );
        auto &clip = result.clips[index];
        require( clip.tracks.empty(), "Duplicate bundled player animation" );
        clip.loops = definition->loops;
        std::vector<std::array<bool, 2>> node_tracks( result.rig.nodes.size() );
        for( std::size_t j = 0; j < input.channels_count; ++j ) {
            const auto &channel = input.channels[j];
            require( channel.target_node && channel.sampler && channel.sampler->input && channel.sampler->output &&
                     channel.sampler->interpolation == cgltf_interpolation_type_linear,
                     "Invalid bundled player animation channel" );
            const auto node = *optional_index( data->nodes, channel.target_node );
            const bool rotation = channel.target_path == cgltf_animation_path_type_rotation;
            const auto &description = result.rig.nodes[node];
            require( description.name.compare( 0, 4, "DEF-" ) == 0 &&
                     ( rotation || ( channel.target_path == cgltf_animation_path_type_translation &&
                                     description.name == "DEF-hips" ) ), "Invalid bundled player animation target" );
            require( !node_tracks[node][rotation], "Duplicate player animation bone channel" );
            node_tracks[node][rotation] = true;

            const auto &times = *channel.sampler->input;
            const auto &values = *channel.sampler->output;
            require( times.type == cgltf_type_scalar && values.type == ( rotation ? cgltf_type_vec4 : cgltf_type_vec3 ) &&
                     times.count > 0 && times.count <= 1024 && times.count == values.count,
                     "Invalid bundled animation key count" );
            for( const auto *accessor : { &times, &values } ) {
                const auto element = cgltf_calc_size( accessor->type, accessor->component_type );
                require( accessor->component_type == cgltf_component_type_r_32f && !accessor->is_sparse,
                         "Invalid bundled player animation accessor" );
                check_region( accessor->buffer_view, accessor->offset, accessor->count, accessor->stride,
                              element, sizeof( float ) );
            }
            animation_track track;
            track.node = node;
            track.kind = rotation ? track_kind::rotation : track_kind::translation;
            track.times.reserve( times.count );
            track.values.reserve( values.count );
            float previous = -1.f;
            for( std::size_t key = 0; key < times.count; ++key ) {
                float time = 0.f;
                vec4 value{};
                require( cgltf_accessor_read_float( &times, key, &time, 1 ) && std::isfinite( time ) &&
                         time >= 0 && time > previous && time <= 30.f &&
                         cgltf_accessor_read_float( &values, key, value.data(), value.size() ) &&
                         std::all_of( value.begin(), value.end(), valid_float ), "Invalid bundled animation keyframe" );
                if( rotation ) {
                    const float length_squared = std::inner_product( value.begin(), value.end(), value.begin(), 0.f );
                    require( std::abs( length_squared - 1.f ) < .01f, "Invalid bundled animation rotation" );
                } else {
                    require( std::abs( value[0] - description.rest_transform.translation[0] ) < 1e-5f &&
                             std::abs( value[1] - description.rest_transform.translation[1] ) < 1e-5f,
                             "Bundled animation contains horizontal root translation" );
                }
                track.times.push_back( time );
                track.values.push_back( value );
                previous = time;
            }
            clip.duration = std::max( clip.duration, track.times.back() );
            clip.tracks.push_back( std::move( track ) );
        }
        require( clip.duration > 0.f, "Bundled animation has no time span" );
    }
    return result;
}

} // namespace

animation_library load_player_animations( const std::string_view bytes )
{
    std::array<fp3d_player_model::activity_clip_definition, player_action_names.size()> definitions;
    for( std::size_t i = 0; i < definitions.size(); ++i ) {
        definitions[i] = { player_action_names[i], i != static_cast<unsigned>( player_action::death ) };
    }
    auto bank = read_animation_bank( bytes, animation_bundle_sha256, definitions.data(),
                                     definitions.data() + definitions.size() );
    animation_library result;
    result.rig = std::move( bank.rig );
    std::move( bank.clips.begin(), bank.clips.end(), result.clips.begin() );
    result.content_hash = std::move( bank.content_hash );
    return result;
}

activity_animation_bank load_activity_animations( const std::string_view bytes, const std::size_t bank )
{
    const auto &definition = activity_banks.at( bank );
    const auto *clips = fp3d_player_model::activity_clips.data();
    return read_animation_bank( bytes, definition.sha256,
                                clips + static_cast<unsigned>( definition.first ),
                                clips + static_cast<unsigned>( definition.end ) );
}

} // namespace fp3d_vrm
