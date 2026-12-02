#include "fp3d_vrm_extensions.h"

#include <algorithm>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "fp3d_vrm_json.h"
#include "fp3d_vrm_model.h"

namespace fp3d_vrm
{
namespace
{

using namespace detail;

void read_metadata( model &result, const JsonObject &vrm )
{
    const auto meta = object( vrm, "meta" );
    result.metadata.name = small_string( meta.get_string( "name", "" ) );
    result.metadata.version = small_string( meta.get_string( "version", "" ) );
    items( meta, "authors", 32, [&]( const JsonValue & value ) {
        result.metadata.authors.push_back( small_string( value.get_string() ) );
    } );
    const char *strings[] = { "copyrightInformation", "contactInformation", "thirdPartyLicenses",
                              "licenseUrl", "otherLicenseUrl", "avatarPermission", "commercialUsage",
                              "creditNotation", "modification"
                            };
    const char *booleans[] = { "allowExcessivelyViolentUsage", "allowExcessivelySexualUsage",
                               "allowPoliticalOrReligiousUsage", "allowAntisocialOrHateUsage", "allowRedistribution"
                             };
    for( const auto *key : strings ) {
        if( meta.has_member( key ) ) {
            result.metadata.license.emplace( key, small_string( meta.get_string( key ) ) );
        }
    }
    for( const auto *key : booleans ) {
        if( meta.has_member( key ) ) {
            result.metadata.license.emplace( key, meta.get_bool( key ) ? "true" : "false" );
        }
    }
}

void read_humanoid( model &result, const JsonObject &vrm )
{
    const auto bones = object( object( vrm, "humanoid" ), "humanBones" );
    for( const auto member : bones ) {
        if( result.humanoid.size() >= 128 ) {
            throw std::runtime_error( "VRM has too many humanoid bones" );
        }
        const auto bone = member.get_object();
        bone.allow_omitted_members();
        const auto node = index( bone.get_int( "node" ), result.nodes.size() );
        result.humanoid.emplace( small_string( member.name() ), node );
    }
}

texture_binding mtoon_texture( const JsonObject &material, const std::string_view name,
                               const std::size_t textures )
{
    texture_binding result;
    if( !material.has_member( name ) ) {
        return result;
    }
    const auto texture = object( material, name );
    result.texture = index( texture.get_int( "index" ), textures );
    result.tex_coord = index( texture.get_int( "texCoord", 0 ), uv_sets );
    result.strength = field( texture, "scale", 1 );
    if( texture.has_object( "extensions" ) ) {
        const auto extensions = object( texture, "extensions" );
        if( extensions.has_object( "KHR_texture_transform" ) ) {
            const auto transform = object( extensions, "KHR_texture_transform" );
            result.tex_coord = index( transform.get_int( "texCoord", result.tex_coord ), uv_sets );
            result.offset = vector<2>( transform, "offset" );
            result.scale = vector<2>( transform, "scale", { 1, 1 } );
            result.rotation = field( transform, "rotation", 0 );
        }
    }
    return result;
}

void read_mtoon( model &result, const JsonObject &document )
{
    if( !document.has_array( "materials" ) ) {
        return;
    }
    const auto materials = document.get_array( "materials" );
    if( materials.size() != result.materials.size() ) {
        throw std::runtime_error( "Inconsistent VRM material list" );
    }
    for( std::size_t i = 0; i < materials.size(); ++i ) {
        const auto input = materials.get_object( i );
        input.allow_omitted_members();
        if( !input.has_object( "extensions" ) ) {
            continue;
        }
        const auto extensions = object( input, "extensions" );
        if( extensions.has_object( "VRMC_materials_hdr_emissiveMultiplier" ) ) {
            const auto hdr = object( extensions, "VRMC_materials_hdr_emissiveMultiplier" );
            result.materials[i].emissive_strength = nonnegative( field( hdr, "emissiveMultiplier", 1 ) );
        }
        if( !extensions.has_object( "VRMC_materials_mtoon" ) ) {
            continue;
        }
        const auto mtoon = object( extensions, "VRMC_materials_mtoon" );
        if( mtoon.get_string( "specVersion", "" ) != "1.0" ) {
            throw std::runtime_error( "Unsupported VRM MToon version" );
        }
        const auto tex = [&]( const std::string_view name ) {
            return mtoon_texture( mtoon, name, result.textures.size() );
        };
        toon_material value;
        value.shade_color = vector<3>( mtoon, "shadeColorFactor" );
        value.shade_texture = tex( "shadeMultiplyTexture" );
        value.shading_shift = field( mtoon, "shadingShiftFactor", 0 );
        value.shading_shift_texture = tex( "shadingShiftTexture" );
        value.shading_toony = unit( field( mtoon, "shadingToonyFactor", .9f ) );
        value.gi_equalization = unit( field( mtoon, "giEqualizationFactor", .9f ) );
        value.matcap_factor = vector<3>( mtoon, "matcapFactor", { 1, 1, 1 } );
        value.matcap_texture = tex( "matcapTexture" );
        value.rim_color = vector<3>( mtoon, "parametricRimColorFactor" );
        value.rim_texture = tex( "rimMultiplyTexture" );
        value.rim_lighting_mix = unit( field( mtoon, "rimLightingMixFactor", 1 ) );
        value.rim_fresnel_power = nonnegative( field( mtoon, "parametricRimFresnelPowerFactor", 5 ) );
        value.rim_lift = field( mtoon, "parametricRimLiftFactor", 0 );
        const auto outline = mtoon.get_string( "outlineWidthMode", "none" );
        if( outline == "worldCoordinates" ) {
            value.outline = outline_mode::world;
        } else if( outline == "screenCoordinates" ) {
            value.outline = outline_mode::screen;
        } else if( outline != "none" ) {
            throw std::runtime_error( "Unsupported VRM outline mode" );
        }
        value.outline_width = nonnegative( field( mtoon, "outlineWidthFactor", 0 ) );
        value.outline_width_texture = tex( "outlineWidthMultiplyTexture" );
        value.outline_color = vector<3>( mtoon, "outlineColorFactor" );
        value.outline_lighting_mix = unit( field( mtoon, "outlineLightingMixFactor", 1 ) );
        value.uv_animation_mask = tex( "uvAnimationMaskTexture" );
        value.uv_scroll = { field( mtoon, "uvAnimationScrollXSpeedFactor", 0 ),
                            field( mtoon, "uvAnimationScrollYSpeedFactor", 0 ) };
        value.uv_rotation = field( mtoon, "uvAnimationRotationSpeedFactor", 0 );
        result.materials[i].transparent_depth_write = mtoon.get_bool( "transparentWithZWrite", false );
        result.materials[i].render_queue_offset = std::clamp( mtoon.get_int( "renderQueueOffsetNumber", 0 ), -9, 9 );
        result.materials[i].toon = std::move( value );
        result.materials[i].unlit = false;
    }
}

override_mode expression_override( const JsonObject &value, const char *key )
{
    const auto mode = value.get_string( key, "none" );
    if( mode == "block" ) {
        return override_mode::block;
    }
    if( mode == "blend" ) {
        return override_mode::blend;
    }
    if( mode != "none" ) {
        throw std::runtime_error( "Unknown VRM expression override" );
    }
    return override_mode::none;
}

void read_expressions( model &result, const JsonObject &vrm )
{
    if( !vrm.has_member( "expressions" ) ) {
        return;
    }
    const auto expressions = object( vrm, "expressions" );
    for( const char *kind : { "preset", "custom" } ) {
        if( !expressions.has_member( kind ) ) {
            continue;
        }
        const auto group = object( expressions, kind );
        for( const auto member : group ) {
            if( result.expressions.size() >= 256 ) {
                throw std::runtime_error( "VRM has too many expressions" );
            }
            const auto input = member.get_object();
            input.allow_omitted_members();
            expression value;
            value.binary = input.get_bool( "isBinary", false );
            value.blink = expression_override( input, "overrideBlink" );
            value.look_at = expression_override( input, "overrideLookAt" );
            value.mouth = expression_override( input, "overrideMouth" );
            items( input, "morphTargetBinds", 4096, [&]( const JsonValue & bind ) {
                const auto entry = bind.get_object();
                entry.allow_omitted_members();
                const auto node = index( entry.get_int( "node" ), result.nodes.size() );
                const auto mesh = result.nodes[node].mesh;
                if( !mesh ) {
                    throw std::runtime_error( "VRM morph target refers to a node without a mesh" );
                }
                const auto target = index( entry.get_int( "index" ), result.meshes[*mesh].weights.size() );
                value.morphs.push_back( { node, target, unit( field( entry, "weight", 1 ) ) } );
            } );
            items( input, "materialColorBinds", 1024, [&]( const JsonValue & bind ) {
                const auto entry = bind.get_object();
                entry.allow_omitted_members();
                const auto material = index( entry.get_int( "material" ), result.materials.size() );
                const auto type = entry.get_string( "type" );
                const std::string_view supported[] = { "color", "emissionColor", "shadeColor", "matcapColor",
                                                       "rimColor", "outlineColor"
                                                     };
                if( std::find( std::begin( supported ), std::end( supported ), type ) == std::end( supported ) ) {
                    throw std::runtime_error( "Unknown VRM expression color bind" );
                }
                value.colors.push_back( { material, type, vector<4>( entry, "targetValue" ) } );
            } );
            items( input, "textureTransformBinds", 1024, [&]( const JsonValue & bind ) {
                const auto entry = bind.get_object();
                entry.allow_omitted_members();
                const auto material = index( entry.get_int( "material" ), result.materials.size() );
                value.texture_transforms.push_back( { material, vector<2>( entry, "scale", { 1, 1 } ),
                                                      vector<2>( entry, "offset" ) } );
            } );
            if( !result.expressions.emplace( small_string( member.name() ), std::move( value ) ).second ) {
                throw std::runtime_error( "Duplicate VRM expression name" );
            }
        }
    }
}

angle_range read_angle( const JsonObject &input, const char *key )
{
    angle_range result;
    if( input.has_member( key ) ) {
        const auto item = object( input, key );
        result.input_max = nonnegative( field( item, "inputMaxValue", 90 ) );
        result.output_scale = nonnegative( field( item, "outputScale", 10 ) );
    }
    return result;
}

void read_look_at( model &result, const JsonObject &vrm )
{
    if( !vrm.has_member( "lookAt" ) ) {
        return;
    }
    const auto input = object( vrm, "lookAt" );
    const auto type = input.get_string( "type", "bone" );
    if( type != "bone" && type != "expression" ) {
        throw std::runtime_error( "Unknown VRM LookAt type" );
    }
    result.gaze = look_at{ type == "expression", vector<3>( input, "offsetFromHeadBone" ),
                           read_angle( input, "rangeMapHorizontalInner" ), read_angle( input, "rangeMapHorizontalOuter" ),
                           read_angle( input, "rangeMapVerticalUp" ), read_angle( input, "rangeMapVerticalDown" ),
                           std::nullopt };
}

void read_springs( model &result, const JsonObject &extensions )
{
    if( !extensions.has_member( "VRMC_springBone" ) ) {
        return;
    }
    const auto input = object( extensions, "VRMC_springBone" );
    if( input.get_string( "specVersion", "" ) != "1.0" ) {
        throw std::runtime_error( "Unsupported VRM Spring Bone version" );
    }
    items( input, "colliders", 512, [&]( const JsonValue & value ) {
        const auto entry = value.get_object();
        entry.allow_omitted_members();
        const auto node = index( entry.get_int( "node" ), result.nodes.size() );
        const auto shape = object( entry, "shape" );
        const bool capsule = shape.has_object( "capsule" );
        if( capsule == shape.has_object( "sphere" ) ) {
            throw std::runtime_error( "Invalid VRM collider shape" );
        }
        const auto geometry = object( shape, capsule ? "capsule" : "sphere" );
        result.colliders.push_back( { node, vector<3>( geometry, "offset" ),
                                      nonnegative( field( geometry, "radius", 0 ) ),
                                      capsule ? std::optional<vec3>( vector<3>( geometry, "tail" ) ) : std::nullopt } );
    } );
    std::vector<std::vector<std::uint32_t>> groups;
    items( input, "colliderGroups", 512, [&]( const JsonValue & value ) {
        const auto entry = value.get_object();
        entry.allow_omitted_members();
        std::vector<std::uint32_t> group;
        items( entry, "colliders", 512, [&]( const JsonValue & collider ) {
            group.push_back( index( collider.get_int(), result.colliders.size() ) );
        } );
        groups.push_back( std::move( group ) );
    } );
    std::size_t remaining_joints = 4096;
    items( input, "springs", 512, [&]( const JsonValue & value ) {
        const auto entry = value.get_object();
        entry.allow_omitted_members();
        spring chain;
        if( entry.has_member( "center" ) ) {
            chain.center = index( entry.get_int( "center" ), result.nodes.size() );
        }
        std::vector<bool> collider_flags( result.colliders.size(), false );
        items( entry, "colliderGroups", 512, [&]( const JsonValue & group ) {
            for( auto id : groups[index( group.get_int(), groups.size() )] ) {
                collider_flags[id] = true;
            }
        } );
        for( std::size_t i = 0; i < collider_flags.size(); ++i ) {
            if( collider_flags[i] ) {
                chain.colliders.push_back( i );
            }
        }
        items( entry, "joints", 256, [&]( const JsonValue & value ) {
            if( !remaining_joints-- ) {
                throw std::runtime_error( "VRM exceeds the Spring Bone joint limit" );
            }
            const auto joint = value.get_object();
            joint.allow_omitted_members();
            const auto node = index( joint.get_int( "node" ), result.nodes.size() );
            auto ancestor = result.nodes[node].parent;
            if( !chain.joints.empty() ) {
                while( ancestor && *ancestor != chain.joints.back().node ) {
                    ancestor = result.nodes[*ancestor].parent;
                }
                if( !ancestor ) {
                    throw std::runtime_error( "VRM Spring Bone joints are outside their chain" );
                }
            }
            chain.joints.push_back( { node, nonnegative( field( joint, "hitRadius", 0 ) ),
                                      nonnegative( field( joint, "stiffness", 1 ) ),
                                      nonnegative( field( joint, "gravityPower", 0 ) ),
                                      vector<3>( joint, "gravityDir", { 0, -1, 0 } ),
                                      unit( field( joint, "dragForce", .5f ) ) } );
        } );
        if( chain.joints.empty() ) {
            throw std::runtime_error( "VRM Spring Bone chain has no joints" );
        }
        result.springs.push_back( std::move( chain ) );
    } );
}

vec3 axis( const std::string &name )
{
    if( name == "X" || name == "PositiveX" ) {
        return { 1, 0, 0 };
    }
    if( name == "Y" || name == "PositiveY" ) {
        return { 0, 1, 0 };
    }
    if( name == "Z" || name == "PositiveZ" ) {
        return { 0, 0, 1 };
    }
    if( name == "NegativeX" ) {
        return { -1, 0, 0 };
    }
    if( name == "NegativeY" ) {
        return { 0, -1, 0 };
    }
    if( name == "NegativeZ" ) {
        return { 0, 0, -1 };
    }
    throw std::runtime_error( "Unknown VRM node constraint axis" );
}

void read_constraints( model &result, const JsonObject &document )
{
    const auto nodes = document.get_array( "nodes" );
    std::vector<std::optional<constraint>> constraints( result.nodes.size() );
    for( std::size_t i = 0; i < nodes.size(); ++i ) {
        const auto node = nodes.get_object( i );
        node.allow_omitted_members();
        if( !node.has_object( "extensions" ) ) {
            continue;
        }
        const auto extensions = object( node, "extensions" );
        if( !extensions.has_member( "VRMC_node_constraint" ) ) {
            continue;
        }
        const auto extension = object( extensions, "VRMC_node_constraint" );
        if( extension.get_string( "specVersion", "" ) != "1.0" ) {
            throw std::runtime_error( "Unsupported VRM node constraint version" );
        }
        const auto input = object( extension, "constraint" );
        for( const auto *name : { "roll", "aim", "rotation" } ) {
            if( !input.has_member( name ) ) {
                continue;
            }
            if( constraints[i] ) {
                throw std::runtime_error( "Multiple VRM constraints on one node" );
            }
            const auto entry = object( input, name );
            const std::string_view kind( name );
            const auto source = index( entry.get_int( "source" ), result.nodes.size() );
            const auto mode = kind == "roll" ? constraint_kind::roll : kind == "aim" ? constraint_kind::aim :
                              constraint_kind::rotation;
            const auto direction = kind == "roll" ? axis( entry.get_string( "rollAxis" ) ) : kind == "aim" ?
                                   axis( entry.get_string( "aimAxis" ) ) : vec3{};
            constraints[i] = constraint{ static_cast<std::uint32_t>( i ), source, mode, direction,
                                         unit( field( entry, "weight", 1 ) ) };
        }
        if( !constraints[i] ) {
            throw std::runtime_error( "Empty VRM node constraint" );
        }
    }

    std::vector<std::uint8_t> marks( constraints.size(), 0 );
    std::vector<std::uint32_t> chain;
    for( std::size_t i = 0; i < constraints.size(); ++i ) {
        auto node = static_cast<std::uint32_t>( i );
        while( constraints[node] && marks[node] == 0 ) {
            marks[node] = 1;
            chain.push_back( node );
            node = constraints[node]->source;
        }
        if( marks[node] == 1 ) {
            throw std::runtime_error( "Cyclic VRM node constraints" );
        }
        while( !chain.empty() ) {
            const auto next = chain.back();
            chain.pop_back();
            marks[next] = 2;
            result.constraints.push_back( *constraints[next] );
        }
    }
}
} // namespace

void validate_humanoid( const model &result )
{
    const char *required[] = { "hips", "spine", "head", "leftUpperArm", "leftLowerArm", "leftHand",
                               "rightUpperArm", "rightLowerArm", "rightHand", "leftUpperLeg", "leftLowerLeg",
                               "leftFoot", "rightUpperLeg", "rightLowerLeg", "rightFoot"
                             };
    for( const auto *bone : required ) {
        if( result.humanoid.count( bone ) == 0 ) {
            throw std::runtime_error( std::string( "Missing required VRM humanoid bone: " ) + bone );
        }
    }
    std::vector<bool> used( result.nodes.size() );
    for( const auto &[bone, node] : result.humanoid ) {
        if( used[node] ) {
            throw std::runtime_error( "VRM maps multiple humanoid bones to the same node: " + bone );
        }
        used[node] = true;
    }
}

void read_vrm1_extensions( model &result, const JsonObject &document )
{
    const auto extensions = object( document, "extensions" );
    const auto vrm = object( extensions, "VRMC_vrm" );
    read_metadata( result, vrm );
    read_humanoid( result, vrm );
    read_mtoon( result, document );
    read_expressions( result, vrm );
    read_look_at( result, vrm );
    read_springs( result, extensions );
    read_constraints( result, document );
}

} // namespace fp3d_vrm
