#include "fp3d_vrm_retarget.h"

#include <stdexcept>

#include "fp3d_vrm_pose.h"
#include "fp3d_vrm_rotation.h"

namespace fp3d_vrm
{
namespace
{

using bone_map = std::map<std::string, std::uint32_t, std::less<>>;

struct bone_rule {
    std::string human;
    std::string source;
    std::string tip;
};

const std::vector<bone_rule> &bone_rules()
{
    static const std::vector<bone_rule> rules = [] {
        std::vector<bone_rule> entries{
            { "hips", "DEF-hips", "spine" }, { "spine", "DEF-spine.001", "chest" },
            { "chest", "DEF-spine.002", "upperChest" }, { "upperChest", "DEF-spine.003", "neck" },
            { "neck", "DEF-neck", "head" }, { "head", "DEF-head", "" }
        };
        for( const std::string &side : { std::string( "left" ), std::string( "right" ) } ) {
            const std::string suffix = side == "left" ? ".L" : ".R";
            const auto add = [&]( const std::string &name, const std::string &source, const std::string &tip ) {
                entries.push_back( { side + name, "DEF-" + source + suffix,
                                     tip.empty() ? std::string() : side + tip } );
            };
            add( "Shoulder", "shoulder", "UpperArm" );
            add( "UpperArm", "upper_arm", "LowerArm" );
            add( "LowerArm", "forearm", "Hand" );
            add( "Hand", "hand", "MiddleProximal" );
            add( "UpperLeg", "thigh", "LowerLeg" );
            add( "LowerLeg", "shin", "Foot" );
            add( "Foot", "foot", "Toes" );
            add( "Toes", "toe", "" );
            add( "ThumbMetacarpal", "thumb.01", "ThumbProximal" );
            add( "ThumbProximal", "thumb.02", "ThumbDistal" );
            add( "ThumbDistal", "thumb.03", "" );
            for( const std::string finger : { "Index", "Middle", "Ring", "Little" } ) {
                const std::string rig_name = finger == "Index" ? "f_index" : finger == "Middle" ? "f_middle" :
                                             finger == "Ring" ? "f_ring" : "f_pinky";
                add( finger + "Proximal", rig_name + ".01", finger + "Intermediate" );
                add( finger + "Intermediate", rig_name + ".02", finger + "Distal" );
                add( finger + "Distal", rig_name + ".03", "" );
            }
        }
        return entries;
    }();
    return rules;
}

bone_map source_bones( const model &rig )
{
    bone_map indexes;
    for( const auto node : rig.node_order ) {
        indexes.emplace( rig.nodes[node].name, node );
    }
    bone_map result;
    for( const auto &rule : bone_rules() ) {
        const auto node = indexes.find( rule.source );
        if( node != indexes.end() ) {
            result.emplace( rule.human, node->second );
        }
    }
    return result;
}

vec3 between( const vec3 &point, const vec3 &origin )
{
    return { point[0] - origin[0], point[1] - origin[1], point[2] - origin[2] };
}

vec3 node_position( const std::vector<matrix4> &world, const std::uint32_t node )
{
    const auto &matrix = world[node];
    return { matrix[12], matrix[13], matrix[14] };
}

std::vector<vec4> world_rotations( const model &rig, const std::vector<node_transform> *pose = nullptr )
{
    std::vector<vec4> result( rig.nodes.size() );
    for( const auto index : rig.node_order ) {
        const auto &node = rig.nodes[index];
        const auto &parent = node.parent ? result[*node.parent] : rig.orientation_to_vrm1;
        const auto &rotation = pose ? ( *pose )[index].rotation : node.rest_transform.rotation;
        result[index] = normalized_rotation( compose_rotation( parent, rotation ) );
    }
    return result;
}

vec4 align_direction( const vec3 &from, const vec3 &to )
{
    if( std::hypot( from[0], from[1], from[2] ) < 1e-6f ||
        std::hypot( to[0], to[1], to[2] ) < 1e-6f ) {
        return identity_rotation;
    }
    const auto a = unit_vector( from );
    const auto b = unit_vector( to );
    const float dot = std::inner_product( a.begin(), a.end(), b.begin(), 0.f );
    if( dot < -.99999f ) {
        const auto axis = unit_vector( std::abs( a[1] ) < .8f ? vec3{ -a[2], 0.f, a[0] } :
                                       vec3{ 0.f, -a[2], a[1] } );
        return { axis[0], axis[1], axis[2], 0.f };
    }
    return normalized_rotation( { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2],
                                  a[0] * b[1] - a[1] * b[0], 1.f + dot } );
}

vec4 horizontal_alignment( const std::vector<matrix4> &source, const bone_map &source_map,
                           const std::vector<matrix4> &target, const bone_map &target_map )
{
    const auto sides = []( const auto &world, const auto &bones ) {
        return between( node_position( world, bones.at( "leftUpperLeg" ) ),
                        node_position( world, bones.at( "rightUpperLeg" ) ) );
    };
    const auto a = sides( source, source_map );
    const auto b = sides( target, target_map );
    const float half = .5f * std::atan2( a[2] * b[0] - a[0] * b[2], a[0] * b[0] + a[2] * b[2] );
    return { 0.f, std::sin( half ), 0.f, std::cos( half ) };
}

vec4 sample_track( const animation_track &track, const float time )
{
    const auto after = std::upper_bound( track.times.begin(), track.times.end(), time );
    if( after == track.times.begin() ) {
        return track.values.front();
    }
    if( after == track.times.end() ) {
        return track.values.back();
    }
    const auto end = static_cast<std::size_t>( after - track.times.begin() );
    const auto first = end - 1;
    const float t = ( time - track.times[first] ) / ( track.times[end] - track.times[first] );
    const auto &a = track.values[first];
    const auto &b = track.values[end];
    if( track.kind == track_kind::rotation ) {
        return interpolate_rotation( a, b, t );
    }
    return { a[0] + t * ( b[0] - a[0] ), a[1] + t * ( b[1] - a[1] ),
             a[2] + t * ( b[2] - a[2] ), 0.f };
}

struct bone_mapping {
    std::uint32_t source;
    vec4 corrected_target_rest;
};

std::array<vec3, 2> feet( const std::vector<matrix4> &world, const bone_map &bones )
{
    std::array<vec3, 2> result;
    for( unsigned i = 0; i < result.size(); ++i ) {
        const char *side = i == 0 ? "left" : "right";
        const auto ankle = node_position( world, bones.at( std::string( side ) + "Foot" ) );
        const auto tip = bones.find( std::string( side ) + "Toes" );
        result[i] = tip == bones.end() ? ankle : node_position( world, tip->second );
        result[i][1] = std::min( result[i][1], ankle[1] );
    }
    return result;
}

float lower_foot( const std::array<vec3, 2> &feet )
{
    return std::min( feet[0][1], feet[1][1] );
}

vec3 local_vector( const matrix4 &parent, const vec3 &world )
{
    // The inverse transpose's columns are rows of the inverse linear transform.
    const auto inverse_transpose = normal_matrix( parent );
    return { std::inner_product( world.begin(), world.end(), inverse_transpose.begin(), 0.f ),
             std::inner_product( world.begin(), world.end(), inverse_transpose.begin() + 4, 0.f ),
             std::inner_product( world.begin(), world.end(), inverse_transpose.begin() + 8, 0.f ) };
}

struct frame_pair {
    const retargeted_pose &first;
    const retargeted_pose &second;
    float fraction;
};

frame_pair lookup( const retargeted_clip &clip, float seconds )
{
    seconds = std::isfinite( seconds ) ? std::max( 0.f, seconds ) : 0.f;
    seconds = clip.loops ? std::fmod( seconds, clip.duration ) : std::min( clip.duration, seconds );
    const float frame = seconds / clip.duration * ( clip.frames.size() - 1 );
    const auto low = std::min( clip.frames.size() - 1, static_cast<std::size_t>( frame ) );
    return { clip.frames[low], clip.frames[std::min( low + 1, clip.frames.size() - 1 )], frame - low };
}

vec3 interpolate( const vec3 &a, const vec3 &b, const float t )
{
    return { a[0] + ( b[0] - a[0] ) * t, a[1] + ( b[1] - a[1] ) * t, a[2] + ( b[2] - a[2] ) * t };
}

} // namespace

unsigned retarget_frame_count( const float duration )
{
    return 1 + std::max( 1u, static_cast<unsigned>( std::ceil( duration * retarget_sample_rate - .0001f ) ) );
}

retargeted_animations retarget_player_animations( const model &target, const animation_library &source )
{
    const auto &rig = source.rig;
    const auto source_map = source_bones( rig );
    const auto &target_map = target.humanoid;
    const auto source_rest = world_matrices( rig );
    const auto target_rest = world_matrices( target );
    const auto source_rest_rotations = world_rotations( rig );
    const auto target_rest_rotations = world_rotations( target );
    const auto source_to_target = horizontal_alignment( source_rest, source_map, target_rest, target_map );
    const auto target_to_source = inverse_rotation( source_to_target );
    std::vector<std::optional<bone_mapping>> mapping( target.nodes.size() );
    for( const auto &rule : bone_rules() ) {
        const auto from = source_map.find( rule.human );
        const auto to = target_map.find( rule.human );
        if( from == source_map.end() || to == target_map.end() ) {
            continue;
        }
        if( target.nodes[to->second].matrix ) {
            throw std::runtime_error( "VRM animated humanoid bones must have decomposable local transforms" );
        }
        auto rest = target_rest_rotations[to->second];
        const auto source_tip = source_map.find( rule.tip );
        const auto target_tip = target_map.find( rule.tip );
        if( source_tip != source_map.end() && target_tip != target_map.end() ) {
            const auto a = between( node_position( target_rest, target_tip->second ),
                                    node_position( target_rest, to->second ) );
            const auto b = between( node_position( source_rest, source_tip->second ),
                                    node_position( source_rest, from->second ) );
            rest = compose_rotation( align_direction( a, rotate_vector( source_to_target, b ) ), rest );
        }
        mapping[to->second] = bone_mapping{ from->second, rest };
    }

    retargeted_animations result;
    result.hips = target_map.at( "hips" );
    for( const auto node : target.node_order ) {
        if( mapping[node] ) {
            result.nodes.push_back( node );
        }
    }
    if( result.nodes.size() < 15 || !mapping[result.hips] ) {
        throw std::runtime_error( "VRM humanoid has too few compatible animation bones" );
    }
    const auto source_hips = source_map.at( "hips" );
    const auto source_ref_feet = feet( source_rest, source_map );
    const auto target_ref_feet = feet( target_rest, target_map );
    const float source_ref_height = node_position( source_rest, source_hips )[1];
    const float target_ref_height = node_position( target_rest, result.hips )[1];
    const float source_leg_height = std::max( .05f, source_ref_height - lower_foot( source_ref_feet ) );
    const float leg_ratio = std::clamp( ( target_ref_height - lower_foot( target_ref_feet ) ) /
                                        source_leg_height, .25f, 4.f );
    const auto target_hips_parent = target.nodes[result.hips].parent;
    node_transform basis;
    basis.rotation = target.orientation_to_vrm1;
    const auto root = local_matrix( basis );
    auto source_pose = rest_pose( rig );
    auto target_pose = rest_pose( target );
    std::vector<vec4> target_rotations( target.nodes.size() );
    for( std::size_t action = 0; action < result.clips.size(); ++action ) {
        const auto &input = source.clips[action];
        auto &output = result.clips[action];
        output.duration = input.duration;
        output.loops = input.loops;
        const auto intervals = retarget_frame_count( input.duration ) - 1;
        output.frames.reserve( intervals + 1 );
        for( unsigned frame = 0; frame <= intervals; ++frame ) {
            const float time = input.duration * frame / intervals;
            for( const auto &track : input.tracks ) {
                const auto key = sample_track( track, time );
                auto &bone = source_pose[track.node];
                if( track.kind == track_kind::rotation ) {
                    bone.rotation = key;
                } else {
                    bone.translation = { key[0], key[1], key[2] };
                }
            }
            const auto sampled_source_world = world_matrices( rig, &source_pose );
            const auto sampled_source_rotations = world_rotations( rig, &source_pose );
            retargeted_pose solved;
            solved.rotations.reserve( result.nodes.size() );
            for( const auto node : target.node_order ) {
                const auto &description = target.nodes[node];
                const auto &parent = description.parent ? target_rotations[*description.parent] : target.orientation_to_vrm1;
                if( const auto &mapped = mapping[node] ) {
                    const auto source_index = mapped->source;
                    const auto delta = compose_rotation( sampled_source_rotations[source_index],
                                                         inverse_rotation( source_rest_rotations[source_index] ) );
                    const auto corrected = compose_rotation( compose_rotation( source_to_target, delta ), target_to_source );
                    const auto desired = compose_rotation( corrected, mapped->corrected_target_rest );
                    target_pose[node].rotation = normalized_rotation( compose_rotation( inverse_rotation( parent ), desired ) );
                    solved.rotations.push_back( target_pose[node].rotation );
                }
                target_rotations[node] = normalized_rotation( compose_rotation( parent, target_pose[node].rotation ) );
            }

            const auto &hips_rest = target.nodes[result.hips].rest_transform.translation;
            target_pose[result.hips].translation = hips_rest;
            const float height_change = node_position( sampled_source_world, source_hips )[1] - source_ref_height;
            auto sampled_target_world = world_matrices( target, &target_pose );
            const auto &parent = target_hips_parent ? sampled_target_world[*target_hips_parent] : root;
            vec3 correction{ 0.f, height_change * leg_ratio, 0.f };
            if( input.loops ) {
                const auto source_feet = feet( sampled_source_world, source_map );
                const auto target_feet = feet( sampled_target_world, target_map );
                const float source_lift = std::max( 0.f, lower_foot( source_feet ) - lower_foot( source_ref_feet ) );
                correction[1] = lower_foot( target_ref_feet ) + source_lift * leg_ratio - lower_foot( target_feet );
                // Preserve the source's stance trajectory with a small visual hip correction.
                const unsigned support = source_feet[0][1] <= source_feet[1][1] ? 0 : 1;
                const auto travel = rotate_vector( source_to_target, between( source_feet[support], source_ref_feet[support] ) );
                const float limit = retarget_foot_lock_meters * leg_ratio;
                for( unsigned axis : { 0u, 2u } ) {
                    correction[axis] = std::clamp( target_ref_feet[support][axis] + leg_ratio * travel[axis] -
                                                   target_feet[support][axis], -limit, limit );
                }
            }
            const auto local = local_vector( parent, correction );
            solved.hips_translation = { hips_rest[0] + local[0], hips_rest[1] + local[1], hips_rest[2] + local[2] };
            output.frames.push_back( std::move( solved ) );
        }
    }
    return result;
}

void apply_player_animation( instance &avatar, const retargeted_animations &library,
                             const animation_sample sample, const std::optional<animation_sample> next, float blend )
{
    const auto frames = lookup( library.clips[static_cast<unsigned>( sample.action )], sample.time );
    const auto other = next ? lookup( library.clips[static_cast<unsigned>( next->action )], next->time ) : frames;
    blend = next ? std::clamp( blend, 0.f, 1.f ) : 0.f;
    for( std::size_t i = 0; i < library.nodes.size(); ++i ) {
        const auto a = interpolate_rotation( frames.first.rotations[i], frames.second.rotations[i], frames.fraction );
        avatar.local_transform( library.nodes[i] ).rotation = blend == 0.f ? a :
                interpolate_rotation( a, interpolate_rotation( other.first.rotations[i], other.second.rotations[i],
                                      other.fraction ), blend );
    }
    const auto a = interpolate( frames.first.hips_translation, frames.second.hips_translation, frames.fraction );
    const auto b = interpolate( other.first.hips_translation, other.second.hips_translation, other.fraction );
    avatar.local_transform( library.hips ).translation = interpolate( a, b, blend );
}
} // namespace fp3d_vrm
