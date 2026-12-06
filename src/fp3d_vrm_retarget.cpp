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

bool upper_body_role( std::string_view role )
{
    constexpr std::array<std::string_view, 8> excluded{
        "hips", "spine", "leftUpperLeg", "rightUpperLeg", "leftLowerLeg",
        "rightLowerLeg", "leftFoot", "rightFoot"
    };
    return std::find( excluded.begin(), excluded.end(), role ) == excluded.end() &&
           role != "leftToes" && role != "rightToes";
}

bool descendant_of( const model &rig, std::uint32_t child, std::uint32_t ancestor )
{
    if( child >= rig.nodes.size() || child == ancestor ) {
        return false;
    }
    auto parent = rig.nodes[child].parent;
    for( std::size_t steps = 0; parent && *parent < rig.nodes.size() &&
         steps < rig.nodes.size(); ++steps ) {
        if( *parent == ancestor ) {
            return true;
        }
        parent = rig.nodes[*parent].parent;
    }
    return false;
}

bool plausible_rest_aim( const bone_rule &rule, const vec3 &target, const vec3 &source )
{
    if( rule.human != "hips" && rule.human != "spine" && rule.human != "chest" &&
        rule.human != "upperChest" && rule.human != "neck" ) {
        return true;
    }
    // Root/pelvis helpers can share a height or branch away from the spine.
    // Applying an axial correction to a sideways or inverted segment can
    // rotate the entire torso or leg chain. Transfer the animation delta only.
    return target[1] * source[1] > 0.f &&
           std::abs( target[1] ) >= .20f * std::hypot( target[0], target[1], target[2] );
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
    bool upper_body;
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

namespace
{

struct thinking_arm {
    std::uint32_t shoulder;
    std::uint32_t elbow;
    std::uint32_t wrist;
};

void support_chin( const model &target, const std::vector<matrix4> &world,
                   const std::vector<vec4> &rotations, std::vector<node_transform> &pose,
                   const thinking_arm &arm, std::uint32_t neck, std::uint32_t head,
                   const vec3 &left )
{
    const auto shoulder = node_position( world, arm.shoulder );
    const auto upper = between( node_position( world, arm.elbow ), shoulder );
    const auto lower = between( node_position( world, arm.wrist ), node_position( world, arm.elbow ) );
    const float a = std::hypot( upper[0], upper[1], upper[2] );
    const float b = std::hypot( lower[0], lower[1], lower[2] );
    if( std::min( a, b ) < .01f ) {
        return;
    }
    const auto throat = node_position( world, neck );
    const auto skull = node_position( world, head );
    const auto chin = interpolate( throat, skull, .35f );
    const vec3 goal{ chin[0] - left[2] * .23f * b, chin[1], chin[2] + left[0] * .23f * b };
    const auto reach = between( goal, shoulder );
    const float reach_length = std::hypot( reach[0], reach[1], reach[2] );
    if( reach_length < 1e-5f ) {
        return;
    }
    const auto axis = unit_vector( reach );
    const float along = std::inner_product( upper.begin(), upper.end(), axis.begin(), 0.f );
    const auto elbow_side = between( upper, interpolate( {}, axis, along ) );
    if( std::hypot( elbow_side[0], elbow_side[1], elbow_side[2] ) < 1e-5f ) {
        return;
    }
    const auto direction = unit_vector( elbow_side );
    const float d = std::clamp( reach_length, std::abs( a - b ) + .001f, a + b - .001f );
    const float projection = ( a * a - b * b + d * d ) / ( 2.f * d );
    const float bend = std::sqrt( std::max( 0.f, a * a - projection * projection ) );
    const vec3 upper_goal{ projection * axis[0] + bend * direction[0],
                           projection * axis[1] + bend * direction[1],
                           projection * axis[2] + bend * direction[2] };
    const auto upper_turn = align_direction( upper, upper_goal );
    const auto lower_turn = align_direction( rotate_vector( upper_turn, lower ),
                            between( interpolate( {}, axis, d ), upper_goal ) );
    const auto parent_rotation = [&]( std::uint32_t node ) -> const vec4 & {
        const auto parent = target.nodes[node].parent;
        return parent ? rotations[*parent] : target.orientation_to_vrm1;
    };
    const auto turn = [&]( std::uint32_t node, const vec4 &parent, const vec4 &world_delta ) {
        const auto local_delta = compose_rotation( compose_rotation( inverse_rotation( parent ),
                                 world_delta ), parent );
        pose[node].rotation = normalized_rotation( compose_rotation( local_delta, pose[node].rotation ) );
    };
    turn( arm.shoulder, parent_rotation( arm.shoulder ), upper_turn );
    turn( arm.elbow, compose_rotation( upper_turn, parent_rotation( arm.elbow ) ), lower_turn );
    turn( head, parent_rotation( head ), { left[0] * .06f, 0.f, left[2] * .06f, .998198f } );
}

// Only locomotion uses this correction. Keep the intentional poses in
// crouching, death and the separate activity bank exactly as they were authored.
void limit_pmx_forward_lean( const model &target, const std::vector<matrix4> &world,
                             const std::vector<vec4> &rotations, std::vector<node_transform> &pose,
                             float max_degrees )
{
    const auto &bones = target.humanoid;
    const auto spine = bones.find( "spine" );
    const auto neck = bones.find( "neck" );
    const auto tip = neck == bones.end() ? bones.find( "head" ) : neck;
    if( spine == bones.end() || tip == bones.end() ||
        !descendant_of( target, tip->second, spine->second ) ||
        descendant_of( target, bones.at( "leftUpperLeg" ), spine->second ) ||
        descendant_of( target, bones.at( "rightUpperLeg" ), spine->second ) ) {
        return;
    }
    const auto lateral = between( node_position( world, bones.at( "leftUpperLeg" ) ),
                                        node_position( world, bones.at( "rightUpperLeg" ) ) );
    const float span = std::hypot( lateral[0], lateral[2] );
    const auto torso = between( node_position( world, tip->second ), node_position( world, spine->second ) );
    if( span <= 1e-5f || torso[1] <= 1e-5f ) {
        return;
    }
    const float x = lateral[0] / span;
    const float z = lateral[2] / span;
    constexpr float rad = 3.14159265f / 180.f;
    const float lean = std::atan2( z * torso[0] - x * torso[2], torso[1] );
    const float turn = std::clamp( lean - max_degrees * rad, 0.f, 30.f * rad );
    if( turn <= 0.f ) {
        return;
    }
    const auto parent = target.nodes[spine->second].parent;
    const auto &orientation = parent ? rotations[*parent] : target.orientation_to_vrm1;
    const float sin = std::sin( .5f * turn );
    const vec4 delta{ x * sin, 0.f, z * sin, std::cos( .5f * turn ) };
    const auto local = compose_rotation( compose_rotation( inverse_rotation( orientation ), delta ),
                                         orientation );
    auto &rotation = pose[spine->second].rotation;
    rotation = normalized_rotation( compose_rotation( local, rotation ) );
}

void close_pmx_locomotion_seam( retargeted_clip &clip, unsigned intervals )
{
    // Leave the majority of the source clip untouched. Only ease the authored
    // endpoint onto the first pose, including the retargeter's hip offset.
    const unsigned count = std::min( 3u, std::max( 1u, intervals / 4 ) );
    const auto &first = clip.frames.front();
    const auto &last = clip.frames.back();
    std::vector<vec4> corrections;
    corrections.reserve( first.rotations.size() );
    for( std::size_t joint = 0; joint < first.rotations.size(); ++joint ) {
        corrections.push_back( compose_rotation( first.rotations[joint],
                               inverse_rotation( last.rotations[joint] ) ) );
    }
    const auto hip_correction = between( first.hips_translation, last.hips_translation );
    for( unsigned i = 1; i < count; ++i ) {
        auto &frame = clip.frames[intervals - count + i];
        const float t = static_cast<float>( i ) / count;
        const float ease = t * t * ( 3.f - 2.f * t );
        for( std::size_t joint = 0; joint < frame.rotations.size(); ++joint ) {
            const auto offset = interpolate_rotation( identity_rotation, corrections[joint], ease );
            frame.rotations[joint] = normalized_rotation( compose_rotation( offset, frame.rotations[joint] ) );
        }
        for( unsigned axis = 0; axis < hip_correction.size(); ++axis ) {
            frame.hips_translation[axis] += ease * hip_correction[axis];
        }
    }
    clip.frames.back() = first;
}

template<typename Result, typename Source>
void retarget( Result &result, const model &target, const Source &source,
               std::vector<std::uint8_t> *upper_body, const bool ground_contacts,
               std::optional<std::size_t> thinking_clip = std::nullopt )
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
        if( source_tip != source_map.end() && target_tip != target_map.end() &&
            descendant_of( target, target_tip->second, to->second ) ) {
            const auto a = between( node_position( target_rest, target_tip->second ),
                                    node_position( target_rest, to->second ) );
            const auto b = rotate_vector( source_to_target,
                                          between( node_position( source_rest, source_tip->second ),
                                                   node_position( source_rest, from->second ) ) );
            if( plausible_rest_aim( rule, a, b ) ) {
                rest = compose_rotation( align_direction( a, b ), rest );
            }
        }
        mapping[to->second] = bone_mapping{ from->second, rest, upper_body_role( rule.human ) };
    }

    result.hips = target_map.at( "hips" );
    for( const auto node : target.node_order ) {
        if( mapping[node] ) {
            result.nodes.push_back( node );
            if( upper_body ) {
                upper_body->push_back( mapping[node]->upper_body );
            }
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
    auto target_pose = rest_pose( target );
    std::vector<vec4> target_rotations( target.nodes.size() );
    // The library gesture already supplies an elbow direction and body sway.
    // Fit its raised hand to the avatar's chin once while preparing its clip.
    const auto get_bone = [&]( std::string_view role ) -> std::optional<std::uint32_t> {
        const auto found = target_map.find( role );
        return found != target_map.end() && mapping[found->second] ?
               std::optional<std::uint32_t>( found->second ) : std::nullopt;
    };
    const auto get_arm = [&]( std::string_view side ) -> std::optional<thinking_arm> {
        const auto shoulder = get_bone( std::string( side ) + "UpperArm" );
        const auto elbow = get_bone( std::string( side ) + "LowerArm" );
        const auto wrist = get_bone( std::string( side ) + "Hand" );
        return shoulder && elbow && wrist ?
               std::optional<thinking_arm>( thinking_arm{ *shoulder, *elbow, *wrist } ) : std::nullopt;
    };
    const auto neck = thinking_clip ? get_bone( "neck" ) : std::nullopt;
    const auto head = thinking_clip ? get_bone( "head" ) : std::nullopt;
    const auto left = thinking_clip ? get_arm( "left" ) : std::nullopt;
    const auto right = thinking_clip ? get_arm( "right" ) : std::nullopt;
    std::optional<thinking_arm> hand_on_chin;
    for( std::size_t action = 0; action < result.clips.size(); ++action ) {
        const auto &input = source.clips[action];
        auto &output = result.clips[action];
        auto source_pose = rest_pose( rig );
        output.duration = input.duration;
        output.loops = input.loops;
        const auto intervals = retarget_frame_count( input.duration ) - 1;
        const bool pmx_locomotion = target.pmx && ground_contacts;
        const auto locomotion = static_cast<player_action>( action );
        const float standing_lean = locomotion == player_action::idle ? 7.f :
                                    locomotion == player_action::walk ? 11.f :
                                    locomotion == player_action::run ? 23.f : 0.f;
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
                }
                target_rotations[node] = normalized_rotation( compose_rotation( parent, target_pose[node].rotation ) );
            }

            const auto &hips_rest = target.nodes[result.hips].rest_transform.translation;
            target_pose[result.hips].translation = hips_rest;
            const float height_change = node_position( sampled_source_world, source_hips )[1] - source_ref_height;
            auto sampled_target_world = world_matrices( target, &target_pose );
            if( pmx_locomotion && standing_lean > 0.f ) {
                limit_pmx_forward_lean( target, sampled_target_world, target_rotations, target_pose, standing_lean );
            }
            if( thinking_clip == action && neck && head && left && right ) {
                if( !hand_on_chin ) {
                    const auto &world = sampled_target_world;
                    const auto height = [&]( const thinking_arm &arm ) {
                        return node_position( world, arm.wrist )[1];
                    };
                    hand_on_chin = height( *left ) > height( *right ) ? left : right;
                }
                auto lateral = between( node_position( sampled_target_world, left->shoulder ),
                                        node_position( sampled_target_world, right->shoulder ) );
                lateral[1] = 0.f;
                if( std::hypot( lateral[0], lateral[2] ) > 1e-5f ) {
                    support_chin( target, sampled_target_world, target_rotations, target_pose,
                                  *hand_on_chin, *neck, *head, unit_vector( lateral ) );
                }
            }
            for( const auto node : result.nodes ) {
                solved.rotations.push_back( target_pose[node].rotation );
            }
            const auto &parent = target_hips_parent ? sampled_target_world[*target_hips_parent] : root;
            vec3 correction{ 0.f, height_change * leg_ratio, 0.f };
            if( ground_contacts && input.loops ) {
                const auto source_feet = feet( sampled_source_world, source_map );
                const auto target_feet = feet( sampled_target_world, target_map );
                const float source_lift = std::max( 0.f, lower_foot( source_feet ) - lower_foot( source_ref_feet ) );
                correction[1] = lower_foot( target_ref_feet ) + source_lift * leg_ratio - lower_foot( target_feet );
                // Preserve the source's stance trajectory with a small visual hip correction.
                const float height_difference = source_feet[1][1] - source_feet[0][1];
                const float limit = retarget_foot_lock_meters * leg_ratio;
                const auto offset = [&]( unsigned support, unsigned axis ) {
                    const auto travel = rotate_vector( source_to_target,
                                                       between( source_feet[support], source_ref_feet[support] ) );
                    return std::clamp( target_ref_feet[support][axis] + leg_ratio * travel[axis] -
                                       target_feet[support][axis], -limit, limit );
                };
                // Switch continuously through double support on PMX; choosing a
                // single foot here can abruptly jump the entire model sideways.
                const float left_weight = std::clamp( .5f + height_difference / ( .08f * source_leg_height ),
                                                      0.f, 1.f );
                const float left_blend = left_weight * left_weight * ( 3.f - 2.f * left_weight );
                for( unsigned axis : { 0u, 2u } ) {
                    correction[axis] = pmx_locomotion ?
                                       offset( 1, axis ) * ( 1.f - left_blend ) + offset( 0, axis ) * left_blend :
                                       offset( height_difference >= 0.f ? 0 : 1, axis );
                }
            }
            const auto local = local_vector( parent, correction );
            solved.hips_translation = { hips_rest[0] + local[0], hips_rest[1] + local[1], hips_rest[2] + local[2] };
            output.frames.push_back( std::move( solved ) );
        }
        if( pmx_locomotion && output.loops ) {
            close_pmx_locomotion_seam( output, intervals );
        }
    }
}

} // namespace

retargeted_animations retarget_player_animations( const model &target, const animation_library &source )
{
    retargeted_animations result;
    retarget( result, target, source, nullptr, true );
    return result;
}

retargeted_activity_bank retarget_activity_animations( const model &target,
        const activity_animation_bank &source, activity_action first )
{
    retargeted_activity_bank result;
    result.clips.resize( source.clips.size() );
    const int think_index = static_cast<int>( activity_action::think ) - static_cast<int>( first );
    const auto think = think_index >= 0 && static_cast<std::size_t>( think_index ) < source.clips.size() ?
                       std::optional<std::size_t>( think_index ) : std::nullopt;
    retarget( result, target, source, &result.upper_body, false, think );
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

void visit_activity_pose( const retargeted_activities &library, const activity_layers &layers,
                          const activity_bone_visitor &visit )
{
    for( const auto &layer : layers ) {
        if( layer.weight <= 0.f ) {
            continue;
        }
        const auto action = static_cast<unsigned>( layer.action );
        for( std::size_t i = 0; i < activity_banks.size(); ++i ) {
            const auto &description = activity_banks[i];
            const auto first = static_cast<unsigned>( description.first );
            const auto end = static_cast<unsigned>( description.end );
            if( action < first || action >= end || !library.banks[i] ) {
                continue;
            }
            const auto &bank = *library.banks[i];
            const auto frame = lookup( bank.clips[action - first], layer.time );
            const bool upper_body = fp3d_player_model::activity_clips[action].mask ==
                                    fp3d_player_model::activity_mask::upper_body;
            for( std::size_t slot = 0; slot < bank.nodes.size(); ++slot ) {
                if( upper_body && !bank.upper_body[slot] ) {
                    continue;
                }
                const auto node = bank.nodes[slot];
                std::optional<vec3> translation;
                if( node == bank.hips ) {
                    translation = interpolate( frame.first.hips_translation, frame.second.hips_translation,
                                               frame.fraction );
                }
                visit( node, interpolate_rotation( frame.first.rotations[slot], frame.second.rotations[slot],
                                                   frame.fraction ), translation, layer.weight );
            }
            break;
        }
    }
}

void apply_activity_pose( instance &avatar, const retargeted_activities &library,
                          const activity_layers &layers )
{
    visit_activity_pose( library, layers, [&]( const std::uint32_t node, const vec4 &rotation,
    const std::optional<vec3> &translation, const float weight ) {
        auto &target = avatar.local_transform( node );
        target.rotation = interpolate_rotation( target.rotation, rotation, weight );
        if( translation ) {
            target.translation = interpolate( target.translation, *translation, weight );
        }
    } );
}
} // namespace fp3d_vrm
