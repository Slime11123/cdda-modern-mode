#include "fp3d_vrm_extensions.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

#include "fp3d_vrm_json.h"
#include "fp3d_vrm_model.h"

namespace fp3d_vrm
{
namespace
{
using namespace detail;

JsonObject optional_object( const JsonObject &root, const std::string_view key )
{
    return root.has_object( key ) ? object( root, key ) : JsonObject{};
}

vec3 legacy_vector( const JsonObject &root, const std::string_view key, const vec3 &fallback = {} )
{
    if( !root.has_member( key ) ) {
        return fallback;
    }
    const auto value = object( root, key );
    // VRM 0.x serialized these vectors in Unity's axes. Keep them in the
    // glTF node's local space until the same Y rotation as the mesh is applied.
    return { field( value, "x", 0 ), field( value, "y", 0 ), -field( value, "z", 0 ) };
}

vec3 rgb( const vec4 &value )
{
    return { value[0], value[1], value[2] };
}

vec4 linear_color( vec4 value )
{
    for( std::size_t i = 0; i < 3; ++i ) {
        const float s = std::max( 0.f, value[i] );
        value[i] = s <= .04045f ? s / 12.92f : std::pow( ( s + .055f ) / 1.055f, 2.4f );
    }
    return value;
}

texture_binding legacy_texture( const JsonObject &textures, const std::string_view name,
                                const std::size_t texture_count, texture_binding result )
{
    if( textures.has_member( name ) ) {
        const auto image = textures.get_int( name );
        if( image >= 0 ) {
            result.texture = index( image, texture_count );
        }
    }
    return result;
}

void read_legacy_materials( model &result, const JsonObject &vrm )
{
    if( !vrm.has_array( "materialProperties" ) ) {
        return;
    }
    const auto materials = vrm.get_array( "materialProperties" );
    if( materials.size() != result.materials.size() ) {
        throw std::runtime_error( "VRM 0.x material properties do not match the glTF material list" );
    }
    for( std::size_t i = 0; i < materials.size(); ++i ) {
        auto &material = result.materials[i];
        const auto source = materials.get_object( i );
        source.allow_omitted_members();
        material.name = small_string( source.get_string( "name", material.name ) );
        const auto shader = source.get_string( "shader", "" );
        const bool mtoon = shader == "VRM/MToon";
        const bool zwrite = shader == "VRM/UnlitTransparentZWrite";
        const bool transparent = shader == "VRM/UnlitTransparent" || zwrite;
        const bool cutout = shader == "VRM/UnlitCutout";
        if( !mtoon && !transparent && !cutout && shader != "VRM/UnlitTexture" &&
            shader != "UniGLTF/UniUnlit" ) {
            continue;
        }
        const auto floats = optional_object( source, "floatProperties" );
        const auto vectors = optional_object( source, "vectorProperties" );
        const auto textures = optional_object( source, "textureProperties" );
        texture_binding transform = material.base;
        if( vectors.has_member( "_MainTex" ) ) {
            const vec4 offset_scale = vector<4>( vectors, "_MainTex" );
            transform.scale = { offset_scale[2], offset_scale[3] };
            transform.offset = { offset_scale[0], 1.f - offset_scale[1] - offset_scale[3] };
            transform.rotation = 0;
        }
        const auto tex = [&]( const std::string_view name, texture_binding fallback = {} ) {
            auto value = legacy_texture( textures, name, result.textures.size(), fallback );
            if( value.texture && vectors.has_member( "_MainTex" ) ) {
                value.scale = transform.scale;
                value.offset = transform.offset;
                value.rotation = transform.rotation;
            }
            return value;
        };
        material.base = tex( "_MainTex", material.base );
        if( vectors.has_member( "_Color" ) ) {
            material.base_color = linear_color( vector<4>( vectors, "_Color" ) );
        }
        if( floats.has_member( "_CullMode" ) ) {
            const auto cull = field( floats, "_CullMode", 2 );
            material.two_sided = cull == 0;
            material.cull_front = cull == 1;
        }
        const int legacy_queue = source.get_int( "renderQueue", -1 );
        if( !mtoon ) {
            material.unlit = true;
            material.transparent_depth_write = zwrite;
            if( transparent ) {
                material.alpha = alpha_mode::blend;
            } else if( cutout ) {
                material.alpha = alpha_mode::mask;
                material.alpha_cutoff = field( floats, "_Cutoff", .5f );
            }
        } else {
            const float blend = field( floats, "_BlendMode", material.alpha == alpha_mode::mask ? 1 :
                                       material.alpha == alpha_mode::blend ? 2 : 0 );
            material.alpha = blend == 1 ? alpha_mode::mask : blend >= 2 ? alpha_mode::blend : alpha_mode::opaque;
            material.transparent_depth_write = blend == 3;
            material.alpha_cutoff = field( floats, "_Cutoff", .5f );
            material.unlit = false;
            material.normal = tex( "_BumpMap", material.normal );
            material.normal.strength = field( floats, "_BumpScale", 1 );
            material.emission = tex( "_EmissionMap", material.emission );
            if( vectors.has_member( "_EmissionColor" ) ) {
                material.emissive = rgb( vector<4>( vectors, "_EmissionColor" ) );
            }

            toon_material toon;
            toon.shade_color = rgb( linear_color( vector<4>( vectors, "_ShadeColor", { .97f, .81f, .86f, 1 } ) ) );
            toon.shade_texture = tex( "_ShadeTexture", material.base );
            const float shift = std::clamp( field( floats, "_ShadeShift", 0 ), -1.f, 1.f );
            const float toony = std::clamp( field( floats, "_ShadeToony", .9f ), 0.f, 1.f );
            const float upper = 1 + ( shift - 1 ) * toony;
            toon.shading_shift = -( upper + shift ) * .5f;
            toon.shading_toony = 1 - ( upper - shift ) * .5f;
            toon.gi_equalization = std::clamp( 1 - field( floats, "_IndirectLightIntensity", .1f ), 0.f, 1.f );
            toon.matcap_texture = tex( "_SphereAdd" );
            toon.rim_color = rgb( linear_color( vector<4>( vectors, "_RimColor" ) ) );
            toon.rim_texture = tex( "_RimTexture" );
            toon.rim_lighting_mix = std::clamp( field( floats, "_RimLightingMix", 0 ), 0.f, 1.f );
            toon.rim_fresnel_power = nonnegative( field( floats, "_RimFresnelPower", 1 ) );
            toon.rim_lift = field( floats, "_RimLift", 0 );
            const float outline = field( floats, "_OutlineWidthMode", 0 );
            toon.outline = outline == 1 ? outline_mode::world : outline == 2 ? outline_mode::screen : outline_mode::none;
            toon.outline_width = nonnegative( field( floats, "_OutlineWidth", 0 ) ) * ( outline == 2 ? .005f : .01f );
            if( outline == 2 && floats.has_member( "_OutlineScaledMaxDistance" ) ) {
                toon.legacy_outline_distance = nonnegative( field( floats, "_OutlineScaledMaxDistance", 1 ) );
            }
            toon.outline_width_texture = tex( "_OutlineWidthTexture" );
            toon.outline_color = rgb( linear_color( vector<4>( vectors, "_OutlineColor" ) ) );
            if( field( floats, "_OutlineColorMode", 0 ) == 1 ) {
                toon.outline_lighting_mix = std::clamp( field( floats, "_OutlineLightingMix", 1 ), 0.f, 1.f );
            } else {
                toon.outline_lighting_mix = 0;
            }
            toon.uv_animation_mask = tex( "_UvAnimMaskTexture" );
            toon.uv_scroll = { field( floats, "_UvAnimScrollX", 0 ), -field( floats, "_UvAnimScrollY", 0 ) };
            toon.uv_rotation = field( floats, "_UvAnimRotation", 0 ) * 6.283185307f;
            material.toon = std::move( toon );
        }
        if( material.alpha == alpha_mode::blend && legacy_queue >= 0 ) {
            material.render_queue_offset = std::clamp( legacy_queue -
                                           ( material.transparent_depth_write ? 2501 : 3000 ), -9, 9 );
        }
    }
}

std::string humanoid_name( std::string bone )
{
    for( const std::string side : { "left", "right" } ) {
        if( bone == side + "ThumbProximal" ) {
            return side + "ThumbMetacarpal";
        }
        if( bone == side + "ThumbIntermediate" ) {
            return side + "ThumbProximal";
        }
    }
    return bone;
}

std::string expression_name( const JsonObject &input )
{
    const auto preset = input.get_string( "presetName", "unknown" );
    static const std::map<std::string, std::string, std::less<>> names = {
        { "a", "aa" }, { "i", "ih" }, { "u", "ou" }, { "e", "ee" }, { "o", "oh" },
        { "joy", "happy" }, { "sorrow", "sad" }, { "fun", "relaxed" }, { "surprised", "surprised" },
        { "blink_l", "blinkLeft" }, { "blink_r", "blinkRight" },
        { "lookup", "lookUp" }, { "lookdown", "lookDown" }, { "lookleft", "lookLeft" }, { "lookright", "lookRight" }
    };
    const auto match = names.find( preset );
    return match != names.end() ? match->second : preset == "unknown" ?
           small_string( input.get_string( "name", "" ) ) : small_string( preset );
}

void read_legacy_expressions( model &result, const JsonObject &vrm )
{
    const auto blend = optional_object( vrm, "blendShapeMaster" );
    std::vector<std::vector<std::uint32_t>> mesh_nodes( result.meshes.size() );
    for( std::size_t i = 0; i < result.nodes.size(); ++i ) {
        if( result.nodes[i].mesh ) {
            mesh_nodes[*result.nodes[i].mesh].push_back( i );
        }
    }
    std::map<std::string, std::vector<std::uint32_t>, std::less<>> materials_by_name;
    for( std::size_t i = 0; i < result.materials.size(); ++i ) {
        if( !result.materials[i].name.empty() ) {
            materials_by_name[result.materials[i].name].push_back( i );
        }
    }
    std::size_t remaining_binds = 65536;
    items( blend, "blendShapeGroups", 256, [&]( const JsonValue & entry ) {
        const auto value = entry.get_object();
        value.allow_omitted_members();
        const auto name = expression_name( value );
        if( name.empty() ) {
            return;
        }
        expression output;
        output.binary = value.get_bool( "isBinary", false );
        items( value, "binds", 4096, [&]( const JsonValue & bind ) {
            const auto morph = bind.get_object();
            morph.allow_omitted_members();
            const auto mesh = index( morph.get_int( "mesh" ), result.meshes.size() );
            const auto target = index( morph.get_int( "index" ), result.meshes[mesh].weights.size() );
            const float weight = unit( field( morph, "weight", 100 ) * .01f );
            if( mesh_nodes[mesh].size() > remaining_binds ) {
                throw std::runtime_error( "VRM 0.x expands beyond the expression bind limit" );
            }
            remaining_binds -= mesh_nodes[mesh].size();
            for( const auto node : mesh_nodes[mesh] ) {
                output.morphs.push_back( { node, target, weight } );
            }
        } );
        std::map<std::uint32_t, uv_bind> transforms;
        items( value, "materialValues", 1024, [&]( const JsonValue & bind ) {
            const auto material = bind.get_object();
            material.allow_omitted_members();
            const auto found = materials_by_name.find( material.get_string( "materialName", "" ) );
            if( found == materials_by_name.end() ) {
                return;
            }
            if( found->second.size() > remaining_binds ) {
                throw std::runtime_error( "VRM 0.x expands beyond the material bind limit" );
            }
            remaining_binds -= found->second.size();
            const auto property = material.get_string( "propertyName", "" );
            if( property == "_MainTex_ST" || property == "_MainTex_ST_S" || property == "_MainTex_ST_T" ) {
                const vec4 target = vector<4>( material, "targetValue" );
                for( auto id : found->second ) {
                    auto &transform = transforms.try_emplace( id, uv_bind{ id, { 1, 1 }, {} } ).first->second;
                    if( property != "_MainTex_ST_T" ) {
                        transform.scale[0] = target[0];
                        transform.offset[0] = target[2];
                    }
                    if( property != "_MainTex_ST_S" ) {
                        transform.scale[1] = target[1];
                        transform.offset[1] = 1.f - target[3] - target[1];
                    }
                }
                return;
            }
            static const std::map<std::string, std::string, std::less<>> colors = {
                { "_Color", "color" }, { "_EmissionColor", "emissionColor" }, { "_RimColor", "rimColor" },
                { "_ShadeColor", "shadeColor" }, { "_OutlineColor", "outlineColor" }
            };
            const auto type = colors.find( property );
            if( type != colors.end() ) {
                const vec4 target = vector<4>( material, "targetValue" );
                for( auto id : found->second ) {
                    output.colors.push_back( { id, type->second, property == "_EmissionColor" ? target : linear_color( target ) } );
                }
            }
        } );
        for( const auto &entry : transforms ) {
            output.texture_transforms.push_back( entry.second );
        }
        result.expressions.try_emplace( name, std::move( output ) );
    } );
}

angle_range legacy_angle( const JsonObject &first_person, const char *name, const float output )
{
    const auto input = optional_object( first_person, name );
    angle_range range;
    range.input_max = nonnegative( field( input, "xRange", 90 ) );
    range.output_scale = nonnegative( field( input, "yRange", output ) );
    items( input, "curve", 128, [&]( const JsonValue & value ) {
        range.curve.push_back( number( value.get_float() ) );
    } );
    if( range.curve.size() % 4 != 0 ) {
        throw std::runtime_error( "VRM 0.x LookAt curve must contain four values per key" );
    }
    return range;
}

void read_legacy_gaze( model &result, const JsonObject &vrm )
{
    if( !vrm.has_object( "firstPerson" ) ) {
        return;
    }
    const auto first_person = object( vrm, "firstPerson" );
    const auto type = first_person.get_string( "lookAtTypeName", "Bone" );
    const bool use_expressions = type == "BlendShape" || type == "blendshape";
    const float output = use_expressions ? 1.f : 10.f;
    const auto anchor = first_person.get_int( "firstPersonBone", -1 );
    result.gaze = look_at{ use_expressions, legacy_vector( first_person, "firstPersonBoneOffset" ),
                           legacy_angle( first_person, "lookAtHorizontalInner", output ),
                           legacy_angle( first_person, "lookAtHorizontalOuter", output ),
                           legacy_angle( first_person, "lookAtVerticalUp", output ),
                           legacy_angle( first_person, "lookAtVerticalDown", output ),
                           anchor >= 0 ? std::optional<std::uint32_t>( index( anchor, result.nodes.size() ) ) : std::nullopt };
}

void read_legacy_springs( model &result, const JsonObject &vrm )
{
    const auto input = optional_object( vrm, "secondaryAnimation" );
    std::vector<std::vector<std::uint32_t>> groups;
    items( input, "colliderGroups", 512, [&]( const JsonValue & value ) {
        const auto entry = value.get_object();
        entry.allow_omitted_members();
        const auto parent = index( entry.get_int( "node" ), result.nodes.size() );
        std::vector<std::uint32_t> group;
        items( entry, "colliders", 512, [&]( const JsonValue & primitive ) {
            if( result.colliders.size() >= 512 ) {
                throw std::runtime_error( "VRM 0.x has too many colliders" );
            }
            const auto shape = primitive.get_object();
            shape.allow_omitted_members();
            group.push_back( result.colliders.size() );
            result.colliders.push_back( { parent, legacy_vector( shape, "offset" ),
                                          nonnegative( field( shape, "radius", 0 ) ), std::nullopt } );
        } );
        groups.push_back( std::move( group ) );
    } );

    std::vector<std::vector<std::uint32_t>> children( result.nodes.size() );
    for( std::size_t i = 0; i < result.nodes.size(); ++i ) {
        if( result.nodes[i].parent ) {
            children[*result.nodes[i].parent].push_back( i );
        }
    }
    std::vector<bool> claimed( result.nodes.size() );
    items( input, "boneGroups", 512, [&]( const JsonValue & value ) {
        const auto entry = value.get_object();
        entry.allow_omitted_members();
        spring chain;
        chain.legacy_leaf = true;
        const auto center = entry.get_int( "center", -1 );
        if( center >= 0 ) {
            chain.center = index( center, result.nodes.size() );
        }
        items( entry, "colliderGroups", 512, [&]( const JsonValue & value ) {
            const auto &group = groups[index( value.get_int(), groups.size() )];
            chain.colliders.insert( chain.colliders.end(), group.begin(), group.end() );
        } );
        std::sort( chain.colliders.begin(), chain.colliders.end() );
        chain.colliders.erase( std::unique( chain.colliders.begin(), chain.colliders.end() ), chain.colliders.end() );
        const spring_joint properties{ 0, nonnegative( field( entry, "hitRadius", 0 ) ),
                                       nonnegative( field( entry, "stiffiness", 1 ) ),
                                       nonnegative( field( entry, "gravityPower", 0 ) ),
                                       legacy_vector( entry, "gravityDir", { 0, -1, 0 } ),
                                       unit( field( entry, "dragForce", .4f ) ) };
        items( entry, "bones", 512, [&]( const JsonValue & value ) {
            std::vector<std::uint32_t> pending{ index( value.get_int(), result.nodes.size() ) };
            for( std::size_t i = 0; i < pending.size(); ++i ) {
                auto node = pending[i];
                chain.joints.clear();
                while( !claimed[node] ) {
                    claimed[node] = true;
                    auto joint = properties;
                    joint.node = node;
                    chain.joints.push_back( joint );
                    const auto &next = children[node];
                    if( next.size() == 1 ) {
                        node = next.front();
                    } else {
                        pending.insert( pending.end(), next.begin(), next.end() );
                        break;
                    }
                }
                if( !chain.joints.empty() ) {
                    result.springs.push_back( chain );
                }
            }
        } );
    } );
}
} // namespace

void read_vrm0_extensions( model &result, const JsonObject &document )
{
    result.orientation_to_vrm1 = { 0, 1, 0, 0 };
    const auto vrm = object( object( document, "extensions" ), "VRM" );
    const auto meta = object( vrm, "meta" );
    result.metadata.name = small_string( meta.get_string( "title", "" ) );
    result.metadata.version = small_string( meta.get_string( "version", "" ) );
    if( meta.has_string( "author" ) ) {
        result.metadata.authors.push_back( small_string( meta.get_string( "author" ) ) );
    }
    for( const char *key : { "allowedUserName", "violentUssageName", "sexualUssageName",
                             "commercialUssageName", "otherPermissionUrl", "licenseName", "otherLicenseUrl",
                             "contactInformation", "reference" } ) {
        if( meta.has_string( key ) ) {
            result.metadata.license.emplace( key, small_string( meta.get_string( key ) ) );
        }
    }
    const auto humanoid = object( vrm, "humanoid" );
    items( humanoid, "humanBones", 128, [&]( const JsonValue & value ) {
        const auto bone = value.get_object();
        bone.allow_omitted_members();
        const auto name = humanoid_name( small_string( bone.get_string( "bone" ) ) );
        const auto node = bone.get_int( "node", -1 );
        if( node >= 0 && !result.humanoid.emplace( name, index( node, result.nodes.size() ) ).second ) {
            throw std::runtime_error( "Duplicate VRM 0.x humanoid bone" );
        }
    } );
    read_legacy_materials( result, vrm );
    read_legacy_expressions( result, vrm );
    read_legacy_gaze( result, vrm );
    read_legacy_springs( result, vrm );
}

} // namespace fp3d_vrm
