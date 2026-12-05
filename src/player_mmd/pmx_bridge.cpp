#include "fp3d_mmd_model.h"
#include "fp3d_mmd_rig.h"
#include "fp3d_player_model.h"

#include <mmd/pmx.hpp>

#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace fp3d_mmd
{
namespace
{
metadata model_metadata( const mmd::PmxMetadata &source )
{
    if( source.vertexCount <= 0 || source.modelName.size() > 1024 ||
        source.englishName.size() > 1024 ) {
        throw std::runtime_error( "Invalid PMX vertex count or model name" );
    }
    return { source.version > 2.05f, source.modelName.empty() ? source.englishName : source.modelName };
}
} // namespace

metadata probe( const std::string_view bytes )
{
    std::istringstream input( std::string( bytes ), std::ios::binary );
    return model_metadata( mmd::pmx::probe( input ) );
}

parsed_model parse( const std::string_view bytes )
{
    if( bytes.empty() || bytes.size() > pmx_file_limit ) {
        throw std::runtime_error( "PMX file exceeds its size limit or is empty" );
    }
    std::istringstream input( std::string( bytes ), std::ios::binary );
    return describe_model( std::make_shared<const mmd::PmxModel>( mmd::pmx::load( input ) ) );
}

parsed_model describe_model( std::shared_ptr<const mmd::PmxModel> decoded )
{
    parsed_model result;
    result.pmx = std::move( decoded );
    const auto &source = *result.pmx;
    result.info = model_metadata( source.metadata );
    result.vertices = source.vertices.size();
    result.bones = source.bones.size();
    result.morphs = source.morphs.size();
    result.texture_paths.reserve( source.textures.size() );
    for( const auto &texture : source.textures ) {
        result.texture_paths.push_back( texture.storedPath );
    }
    return result;
}

bool valid_cached_pmx( const mmd::PmxModel &source, const std::string_view bytes )
{
    // Compare the decoded header against the selected file. Archive validation
    // also bounds field values and total decoded allocations before this check.
    std::istringstream input( std::string( bytes.substr( 0, pmx_metadata_limit ) ), std::ios::binary );
    if( source.metadata != mmd::pmx::probe( input ) || source.metadata.vertexCount <= 0 ||
        source.vertices.size() != static_cast<std::size_t>( source.metadata.vertexCount ) ||
        source.indices.size() > 3'000'000 || source.textures.size() > 128 ||
        source.materials.size() > 512 || source.bones.size() > 2048 ||
        source.morphs.size() > 2048 || source.displayFrames.size() > 2048 ||
        source.rigidBodies.size() > 2048 || source.joints.size() > 4096 ||
        source.softBodies.size() > 128 ) {
        return false;
    }
    const auto &format = source.format;
    const std::array<std::uint8_t, 8> settings{
        static_cast<std::uint8_t>( format.textEncoding ), source.metadata.additionalUvCount,
        format.vertexIndexSize, format.textureIndexSize, format.materialIndexSize,
        format.boneIndexSize, format.morphIndexSize, format.rigidBodyIndexSize
    };
    if( !std::equal( settings.begin(), settings.end(), bytes.begin() + 9,
    []( std::uint8_t expected, char actual ) { return expected == static_cast<std::uint8_t>( actual ); } ) ) {
        return false;
    }

    const auto reference = []( std::int32_t index, std::size_t size ) {
        return index == -1 || ( index >= 0 && static_cast<std::size_t>( index ) < size );
    };
    const auto bone_reference = [&]( std::int32_t index ) {
        return reference( index, source.bones.size() );
    };
    const auto body_reference = [&]( std::int32_t index ) {
        return reference( index, source.rigidBodies.size() );
    };
    const auto texture_reference = [&]( std::int32_t index ) {
        return reference( index, source.textures.size() );
    };
    const bool version21 = source.metadata.version == 2.1f;
    const auto last_weight_type = version21 ? mmd::PmxWeightType::qdef : mmd::PmxWeightType::sdef;
    if( !std::all_of( source.vertices.begin(), source.vertices.end(), [&]( const auto &vertex ) {
        return vertex.weightType <= last_weight_type &&
               std::all_of( vertex.bones.begin(), vertex.bones.end(), bone_reference );
    } ) || !std::all_of( source.indices.begin(), source.indices.end(), [&]( auto index ) {
        return index < source.vertices.size();
    } ) ) {
        return false;
    }
    std::size_t covered = 0;
    for( const auto &material : source.materials ) {
        if( material.indexCount % 3 || material.indexCount > source.indices.size() - covered ||
            !texture_reference( material.textureIndex ) || !texture_reference( material.sphereTextureIndex ) ||
            material.toonMode > 1 || !reference( material.toonTextureIndex,
                    material.toonMode == 0 ? source.textures.size() : 10 ) ) {
            return false;
        }
        covered += material.indexCount;
    }
    if( covered != source.indices.size() ||
        !std::all_of( source.bones.begin(), source.bones.end(), [&]( const auto &bone ) {
        return bone_reference( bone.parent ) && bone_reference( bone.tailBone ) &&
               bone_reference( bone.inheritParent ) && bone_reference( bone.ikTarget ) &&
               bone.ikLinks.size() <= 128 && std::all_of( bone.ikLinks.begin(), bone.ikLinks.end(),
        [&]( const auto &link ) { return bone_reference( link.bone ); } );
    } ) ) {
        return false;
    }
    // Follow parent chains once so a valid-looking reference cannot introduce a cycle.
    std::vector<std::uint8_t> visit( source.bones.size() );
    for( std::int32_t start = 0; start < static_cast<std::int32_t>( source.bones.size() ); ++start ) {
        auto node = start;
        while( node >= 0 && visit[node] == 0 ) {
            visit[node] = 1;
            node = source.bones[node].parent;
        }
        if( node >= 0 && visit[node] == 1 ) {
            return false;
        }
        node = start;
        while( node >= 0 && visit[node] == 1 ) {
            visit[node] = 2;
            node = source.bones[node].parent;
        }
    }
    const std::array<std::size_t, 11> morph_reference_counts{
        source.morphs.size(), source.vertices.size(), source.bones.size(), source.vertices.size(),
        source.vertices.size(), source.vertices.size(), source.vertices.size(), source.vertices.size(),
        source.materials.size(), source.morphs.size(), source.rigidBodies.size()
    };
    for( const auto &morph : source.morphs ) {
        if( morph.type > ( version21 ? 10 : 8 ) || morph.offsets.size() > 1'000'000 ||
            !std::all_of( morph.offsets.begin(), morph.offsets.end(), [&]( const auto &offset ) {
            return reference( offset.index, morph_reference_counts[morph.type] ) &&
                   ( morph.type != 8 || offset.operation <= 1 );
        } ) ) {
            return false;
        }
    }
    return std::all_of( source.displayFrames.begin(), source.displayFrames.end(), [&]( const auto &frame ) {
        return frame.items.size() <= 16'384 &&
               std::all_of( frame.items.begin(), frame.items.end(), [&]( const auto &item ) {
            return reference( item.index, item.bone ? source.bones.size() : source.morphs.size() );
        } );
    } ) && std::all_of( source.rigidBodies.begin(), source.rigidBodies.end(), [&]( const auto &body ) {
        return bone_reference( body.bone ) && ( !body.physicsEnabled || ( body.mode <= 2 && body.shape <= 2 ) );
    } ) && std::all_of( source.joints.begin(), source.joints.end(), [&]( const auto &joint ) {
        return body_reference( joint.bodyA ) && body_reference( joint.bodyB );
    } ) && ( version21 || source.softBodies.empty() ) &&
           std::all_of( source.softBodies.begin(), source.softBodies.end(), [&]( const auto &body ) {
        return reference( body.material, source.materials.size() ) && body.anchors.size() <= 64'000 &&
               body.pinnedVertices.size() <= 512'000 &&
               std::all_of( body.anchors.begin(), body.anchors.end(), [&]( const auto &anchor ) {
            return body_reference( anchor.rigidBody ) && reference( anchor.vertex, source.vertices.size() );
        } ) && std::all_of( body.pinnedVertices.begin(), body.pinnedVertices.end(), [&]( auto vertex ) {
            return reference( vertex, source.vertices.size() );
        } );
    } );
}

mesh_topology build_mesh_topology( const mmd::PmxModel &source )
{
    mesh_topology topology;
    std::size_t first_index = 0;
    for( const auto &material : source.materials ) {
        if( !material.indexCount ) {
            continue;
        }
        if( material.indexCount % 3 != 0 || material.indexCount > source.indices.size() - first_index ) {
            throw std::runtime_error( "PMX material does not cover whole triangles" );
        }
        auto &draw = topology.emplace_back();
        draw.indices.reserve( material.indexCount );
        std::unordered_map<std::uint32_t, std::uint32_t> local;
        for( std::size_t i = 0; i < material.indexCount; i += 3 ) {
            for( const unsigned corner : { 0u, 2u, 1u } ) {
                const auto vertex = source.indices.at( first_index + i + corner );
                const auto [entry, inserted] = local.try_emplace( vertex, draw.source_vertices.size() );
                if( inserted ) {
                    draw.source_vertices.push_back( vertex );
                }
                draw.indices.push_back( entry->second );
            }
        }
        first_index += material.indexCount;
    }
    return topology;
}

bool valid_mesh_topology( const mmd::PmxModel &source, const mesh_topology &topology )
{
    std::vector<std::size_t> last_draw( source.vertices.size(), 0 );
    std::size_t first_index = 0;
    std::size_t draw_number = 0;
    for( const auto &material : source.materials ) {
        if( !material.indexCount ) {
            continue;
        }
        if( draw_number == topology.size() ) {
            return false;
        }
        const auto &draw = topology[draw_number++];
        if( draw.indices.size() != material.indexCount || material.indexCount % 3 != 0 ||
            material.indexCount > source.indices.size() - first_index ||
            draw.source_vertices.size() > std::min( source.vertices.size(), draw.indices.size() ) ) {
            return false;
        }
        std::size_t next_vertex = 0;
        for( std::size_t i = 0; i < draw.indices.size(); i += 3 ) {
            constexpr std::array<unsigned, 3> winding{ 0, 2, 1 };
            for( std::size_t corner = 0; corner < winding.size(); ++corner ) {
                const auto local = draw.indices[i + corner];
                const auto vertex = source.indices[first_index + i + winding[corner]];
                if( local >= draw.source_vertices.size() || local > next_vertex || vertex >= last_draw.size() ||
                    draw.source_vertices[local] != vertex ) {
                    return false;
                }
                if( local == next_vertex ) {
                    if( last_draw[vertex] == draw_number ) {
                        return false;
                    }
                    last_draw[vertex] = draw_number;
                    ++next_vertex;
                }
            }
        }
        if( next_vertex != draw.source_vertices.size() ) {
            return false;
        }
        first_index += draw.indices.size();
    }
    return draw_number == topology.size() && first_index == source.indices.size();
}

void build_render_mesh( fp3d_player_model::model &resource, mesh_topology topology )
{
    using namespace fp3d_vrm;
    const auto &source = *resource.pmx;
    if( source.indices.empty() ) {
        return;
    }
    const float scale = resource.pmx_rig->meters_per_unit;
    const auto mesh_node = static_cast<std::uint32_t>( resource.nodes.size() );
    auto &skin = resource.skins.emplace_back();
    for( std::uint32_t i = 0; i < source.bones.size(); ++i ) {
        const auto &position = source.bones[i].position;
        auto bind = identity_matrix;
        bind[12] = -position[0] * scale;
        bind[13] = -position[1] * scale;
        bind[14] = position[2] * scale;
        skin.joints.push_back( i );
        skin.inverse_bind.push_back( bind );
    }
    skin.joints.push_back( mesh_node );
    skin.inverse_bind.push_back( identity_matrix );

    std::vector<vertex> vertices;
    vertices.reserve( source.vertices.size() );
    const auto &soft_vertices = resource.pmx_rig->soft_vertices;
    const auto soft_begin = std::max<std::size_t>( source.morphs.size(), 1 );
    auto soft = soft_vertices.begin();
    for( const auto &input : source.vertices ) {
        const auto index = vertices.size();
        auto &output = vertices.emplace_back();
        output.position = { input.position[0] * scale, input.position[1] * scale, -input.position[2] * scale };
        output.normal = { input.normal[0], input.normal[1], -input.normal[2] };
        output.uv[0] = input.uv;
        for( unsigned i = 1; i < output.uv.size(); ++i ) {
            output.uv[i] = { input.additionalUv[i - 1][0], input.additionalUv[i - 1][1] };
        }
        if( input.weightType == mmd::PmxWeightType::sdef && input.bones[0] >= 0 && input.bones[1] >= 0 &&
            static_cast<unsigned>( input.bones[0] ) < source.bones.size() &&
            static_cast<unsigned>( input.bones[1] ) < source.bones.size() ) {
            output.pmx_skin_mode = 1;
            for( unsigned i = 0; i < output.sdef_center.size(); ++i ) {
                const float direction = i == 2 ? -scale : scale;
                output.sdef_center[i] = input.sdefC[i] * direction;
                output.sdef_half_delta[i] = ( input.sdefR0[i] - input.sdefR1[i] ) * .5f * direction;
            }
        } else if( input.weightType == mmd::PmxWeightType::qdef ) {
            output.pmx_skin_mode = 2;
        }
        if( soft != soft_vertices.end() && *soft == index ) {
            const auto slot = soft_begin + 7 * ( soft - soft_vertices.begin() );
            // The low two bits select the skinning equation. The high bits index the soft pose data.
            output.pmx_skin_mode |= static_cast<std::uint32_t>( slot ) << 2;
            ++soft;
        }
        float total = 0.f;
        for( unsigned i = 0; i < input.bones.size(); ++i ) {
            if( input.bones[i] >= 0 && static_cast<unsigned>( input.bones[i] ) < source.bones.size() &&
                input.weights[i] > 0.f ) {
                output.joints[i] = static_cast<std::uint16_t>( input.bones[i] );
                output.weights[i] = std::min( input.weights[i], 1.f );
                total += output.weights[i];
            }
        }
        if( total > 0.f ) {
            for( auto &weight : output.weights ) {
                weight /= total;
            }
        } else {
            output.joints[0] = static_cast<std::uint16_t>( mesh_node );
            output.weights[0] = 1.f;
        }
    }

    std::vector<bool> transparent( resource.images.size() );
    for( std::size_t i = 0; i < resource.images.size(); ++i ) {
        const auto &pixels = resource.images[i].rgba;
        for( std::size_t alpha = 3; alpha < pixels.size(); alpha += 4 ) {
            if( pixels[alpha] != 255 ) {
                transparent[i] = true;
                break;
            }
        }
    }
    auto &mesh = resource.meshes.emplace_back();
    mesh.weights.resize( source.morphs.size() );
    std::array<std::optional<std::uint32_t>, 10> shared_toon;
    const auto toon_ramp = [&]( unsigned index ) {
        if( !shared_toon[index] ) {
            image_rgba ramp{ 1, 64, {} };
            for( unsigned row = 0; row < ramp.height; ++row ) {
                const auto dark = static_cast<std::uint8_t>( 153 + index * 5 );
                const auto value = row < 28 + index ? std::uint8_t{ 255 } : dark;
                ramp.rgba.insert( ramp.rgba.end(), { value, value, value, 255 } );
            }
            texture binding;
            binding.image = static_cast<std::uint32_t>( resource.images.size() );
            binding.sampler.wrap_s = binding.sampler.wrap_t = 33071;
            resource.images.push_back( std::move( ramp ) );
            shared_toon[index] = static_cast<std::uint32_t>( resource.textures.size() );
            resource.textures.push_back( binding );
        }
        return shared_toon[index];
    };
    std::vector<bool> animated_alpha( source.materials.size() );
    for( const auto &morph : source.morphs ) {
        if( morph.type != 8 ) {
            continue;
        }
        for( const auto &offset : morph.offsets ) {
            const float neutral = offset.operation == 0 ? 1.f : 0.f;
            if( offset.materialVectors[0][3] == neutral && offset.materialVectors[4][3] == neutral ) {
                continue;
            }
            if( offset.index == -1 ) {
                std::fill( animated_alpha.begin(), animated_alpha.end(), true );
            } else if( offset.index >= 0 && static_cast<std::size_t>( offset.index ) < animated_alpha.size() ) {
                animated_alpha[offset.index] = true;
            }
        }
    }
    std::vector<std::vector<sparse_vertex_morph>> vertex_morphs( vertices.size() );
    for( std::uint32_t morph = 0; morph < source.morphs.size(); ++morph ) {
        const auto &input = source.morphs[morph];
        if( input.type != 1 && ( input.type < 3 || input.type >= 3 + uv_sets ) ) {
            continue;
        }
        for( const auto &offset : input.offsets ) {
            if( offset.index < 0 || static_cast<std::size_t>( offset.index ) >= vertices.size() ) {
                continue;
            }
            sparse_vertex_morph delta{ 0, morph };
            if( input.type == 1 ) {
                delta.position = { offset.vector3[0] * scale, offset.vector3[1] * scale,
                                   -offset.vector3[2] * scale };
            } else {
                delta.uv = { offset.vector4[0], offset.vector4[1] };
                delta.uv_channel = input.type - 3;
            }
            vertex_morphs[offset.index].push_back( delta );
        }
    }
    auto partition = topology.begin();
    for( const auto &input : source.materials ) {
        auto &material = resource.materials.emplace_back();
        material.name = input.name;
        material.pmx = true;
        material.base_color = input.diffuse;
        material.metallic = 0.f;
        material.roughness = .85f;
        material.two_sided = ( input.drawFlags & 1 ) != 0;
        if( input.textureIndex >= 0 && static_cast<unsigned>( input.textureIndex ) < source.textures.size() ) {
            material.base.texture = static_cast<unsigned>( input.textureIndex );
            if( transparent[resource.textures[*material.base.texture].image] ) {
                material.alpha = alpha_mode::blend;
            }
        }
        if( material.base_color[3] < .999f || animated_alpha[resource.materials.size() - 1] ) {
            material.alpha = alpha_mode::blend;
        }
        auto &toon = material.toon.emplace();
        toon.shade_color = { .65f, .65f, .65f };
        if( input.toonMode == 1 && input.toonTextureIndex >= 0 && input.toonTextureIndex < 10 ) {
            toon.shade_texture.texture = toon_ramp( input.toonTextureIndex );
        } else if( input.toonMode == 0 && input.toonTextureIndex >= 0 &&
                   static_cast<unsigned>( input.toonTextureIndex ) < source.textures.size() ) {
            toon.shade_texture.texture = static_cast<unsigned>( input.toonTextureIndex );
        }
        if( input.sphereMode > 0 && input.sphereMode <= 3 && input.sphereTextureIndex >= 0 &&
            static_cast<unsigned>( input.sphereTextureIndex ) < source.textures.size() ) {
            material.sphere_mode = input.sphereMode;
            toon.matcap_texture.texture = static_cast<unsigned>( input.sphereTextureIndex );
            toon.matcap_texture.tex_coord = input.sphereMode == 3 ? 1 : 0;
        }
        if( input.drawFlags & 0x10 ) {
            toon.outline = outline_mode::world;
            toon.outline_width = std::clamp( input.edgeSize * scale * .1f, 0.f, .025f );
            toon.outline_color = { input.edgeColor[0], input.edgeColor[1], input.edgeColor[2] };
        }
        if( !input.indexCount ) {
            continue;
        }
        auto &draw = mesh.primitives.emplace_back();
        draw.material = static_cast<std::uint32_t>( resource.materials.size() - 1 );
        draw.normals = true;
        draw.skinned = true;
        draw.indices = std::move( partition->indices );
        draw.vertices.reserve( partition->source_vertices.size() );
        for( const auto index : partition->source_vertices ) {
            for( auto offset : vertex_morphs[index] ) {
                offset.vertex = static_cast<std::uint32_t>( draw.vertices.size() );
                draw.sparse_morphs.push_back( offset );
            }
            draw.vertices.push_back( vertices[index] );
        }
        ++partition;
    }
    auto &node = resource.nodes.emplace_back();
    node.mesh = 0;
    node.skin = 0;
    resource.scene_roots.push_back( mesh_node );
    resource.node_order.push_back( mesh_node );
}
} // namespace fp3d_mmd
