#include "fp3d_mmd_actions.h"

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <utility>

#include "fp3d_iris_layout.h"
#include "fp3d_vrm_pose.h"
#include "fp3d_vrm_rotation.h"

namespace fp3d_player_model
{

namespace
{
vec4 pmx_rotation( const vec4 &rotation )
{
    return { -rotation[0], -rotation[1], rotation[2], rotation[3] };
}

std::optional<fp3d_mmd::bone_control> standing_chest_correction( const fp3d_mmd::rig_description &rig )
{
    const auto spine = rig.humanoid.find( "spine" );
    const auto chest = rig.humanoid.find( "chest" );
    const auto neck = rig.humanoid.find( "neck" );
    const auto left = rig.humanoid.find( "leftUpperLeg" );
    const auto right = rig.humanoid.find( "rightUpperLeg" );
    if( spine == rig.humanoid.end() || chest == rig.humanoid.end() || neck == rig.humanoid.end() ||
        left == rig.humanoid.end() || right == rig.humanoid.end() ) {
        return std::nullopt;
    }
    const auto &waist = rig.bones[spine->second].position;
    const auto &sternum = rig.bones[chest->second].position;
    const auto &throat = rig.bones[neck->second].position;
    const auto &left_leg = rig.bones[left->second].position;
    const auto &right_leg = rig.bones[right->second].position;
    const float lateral_x = left_leg[0] - right_leg[0];
    const float lateral_z = left_leg[2] - right_leg[2];
    const float span = std::hypot( lateral_x, lateral_z );
    const float upper_height = throat[1] - sternum[1];
    const float torso_height = throat[1] - waist[1];
    if( span <= 1e-5f || upper_height <= 1e-5f || torso_height <= upper_height ) {
        return std::nullopt;
    }
    const float left_x = lateral_x / span;
    const float left_z = lateral_z / span;
    const float rearward = left_x * ( throat[2] - waist[2] ) - left_z * ( throat[0] - waist[0] );
    constexpr float radians = 3.14159265f / 180.f;
    const float lean = std::atan2( rearward, torso_height );
    const float correction = std::clamp( ( lean - 2.f * radians ) * torso_height / upper_height,
                                         0.f, 18.f * radians );
    if( correction == 0.f ) {
        return std::nullopt;
    }
    const float axis = -std::sin( correction * .5f );
    return fp3d_mmd::bone_control{ chest->second, { { left_x * axis, 0.f, left_z * axis,
                                   std::cos( correction * .5f ) }, {} }, false, true, 1.f, true };
}

std::vector<fp3d_mmd::bone_control> standing_arm_corrections( instance &avatar,
        const fp3d_vrm::retargeted_animations &shared,
        const std::optional<fp3d_mmd::bone_control> &chest )
{
    const auto &model = *avatar.resource();
    const auto left = model.humanoid.find( "leftUpperArm" );
    const auto right = model.humanoid.find( "rightUpperArm" );
    if( left == model.humanoid.end() || right == model.humanoid.end() ) {
        return {};
    }
    const auto &idle = shared.clips[static_cast<unsigned>( player_action::idle )];
    if( idle.frames.empty() || idle.duration <= 0.f ) {
        return {};
    }
    fp3d_vrm::apply_player_animation( avatar, shared, { player_action::idle, idle.duration * .125f } );
    if( chest ) {
        auto &rotation = avatar.local_transform( chest->node ).rotation;
        rotation = fp3d_vrm::compose_rotation( rotation, pmx_rotation( chest->transform.rotation ) );
    }
    const auto world = fp3d_vrm::world_matrices( model, &avatar.pose() );
    avatar.reset_pose();
    const auto offset = [&]( std::uint32_t from, std::uint32_t to, unsigned axis ) {
        return world[to][12 + axis] - world[from][12 + axis];
    };
    const float dx = offset( right->second, left->second, 0 );
    const float dz = offset( right->second, left->second, 2 );
    const float span = std::hypot( dx, dz );
    if( span <= 1e-5f ) {
        return {};
    }
    const float left_x = dx / span;
    const float left_z = dz / span;
    std::vector<fp3d_mmd::bone_control> result;
    for( const auto &[shoulder, elbow_role] : { std::pair{ left->second, "leftLowerArm" },
         std::pair{ right->second, "rightLowerArm" } } ) {
        const auto elbow = model.humanoid.find( elbow_role );
        if( elbow == model.humanoid.end() ) {
            continue;
        }
        const float down = -offset( shoulder, elbow->second, 1 );
        const float rear = left_z * offset( shoulder, elbow->second, 0 ) -
                           left_x * offset( shoulder, elbow->second, 2 );
        if( down <= 1e-5f ) {
            continue;
        }
        constexpr float rad = 3.14159265f / 180.f;
        const float swing = std::clamp( std::atan2( rear, down ) - 6.f * rad, 0.f, 36.f * rad );
        if( swing == 0.f ) {
            continue;
        }
        const auto upper_frame = fp3d_vrm::decompose_local_matrix( world[shoulder] );
        const auto lower_frame = fp3d_vrm::decompose_local_matrix( world[elbow->second] );
        if( !upper_frame || !lower_frame ) {
            continue;
        }
        const float axis = -std::sin( swing * .5f );
        const vec4 forward{ left_x * axis, 0.f, left_z * axis, std::cos( swing * .5f ) };
        const auto correction = [&]( std::uint32_t node, const node_transform &frame, const vec4 &turn ) {
            const auto local = fp3d_vrm::compose_rotation( fp3d_vrm::compose_rotation(
                                   fp3d_vrm::inverse_rotation( frame.rotation ), turn ), frame.rotation );
            result.push_back( { node, { pmx_rotation( local ), {} }, false, true, 1.f, true } );
        };
        // Advance the upper arm and preserve the forearm's relaxed angle.
        correction( shoulder, *upper_frame, forward );
        correction( elbow->second, *lower_frame, fp3d_vrm::inverse_rotation( forward ) );
    }
    return result;
}
} // namespace

vmd_actions read_vmd_actions( const model_catalog &catalog, const std::string &selection,
                              std::string *fingerprint, const std::filesystem::path &cache,
                              bool populate_disk )
{
    static constexpr std::array<std::string_view, player_action_names.size()> names{
        "idle", "walk", "run", "crouch-idle", "crouch-walk", "death"
    };
    const std::string prefix = "motions/" + std::filesystem::u8path( selection ).stem().u8string() + '/';
    vmd_actions clips;
    struct cached_motion {
        std::string hash;
        fp3d_mmd::motion_clip clip;
        std::size_t encoded_bytes;
    };
    static std::mutex mutex;
    static std::vector<cached_motion> resident;
    static std::size_t resident_bytes = 0;
    for( unsigned i = 0; i < clips.size(); ++i ) {
        const auto relative = prefix + std::string( names[i] ) + ".vmd";
        std::string bytes;
        try {
            bytes = catalog.read_companion_file( selection, relative, fp3d_mmd::vmd_file_limit );
        } catch( const std::runtime_error & ) {
            if( fingerprint ) {
                *fingerprint += '/';
            }
            continue;
        }
        try {
            const auto hash = fp3d_iris::cache_sha256( bytes );
            if( fingerprint ) {
                *fingerprint += '/' + hash;
            }
            const std::lock_guard lock( mutex );
            const auto known = std::find_if( resident.begin(), resident.end(), [&]( const auto &entry ) {
                return entry.hash == hash;
            } );
            if( !hash.empty() && known != resident.end() ) {
                if( populate_disk ) {
                    known->clip = fp3d_vrm::load_cached_vmd( cache, bytes, hash );
                }
                clips[i] = known->clip;
                std::rotate( known, std::next( known ), resident.end() );
            } else {
                clips[i] = fp3d_vrm::load_cached_vmd( cache, bytes, hash );
                if( !hash.empty() ) {
                    constexpr std::size_t budget = 24 * 1024 * 1024;
                    while( !resident.empty() && ( resident.size() >= 12 || resident_bytes + bytes.size() > budget ) ) {
                        resident_bytes -= resident.front().encoded_bytes;
                        resident.erase( resident.begin() );
                    }
                    resident.push_back( { hash, clips[i], bytes.size() } );
                    resident_bytes += bytes.size();
                }
            }
        } catch( const std::runtime_error &error ) {
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: player VMD %s ignored: %s",
                         names[i].data(), error.what() );
        }
    }
    return clips;
}

unsigned apply_vmd_actions( const vmd_actions &motions, const model &target,
                            fp3d_vrm::retargeted_animations &animations )
{
    unsigned applied = 0;
    for( unsigned i = 0; i < motions.size(); ++i ) {
        if( !motions[i].source ) {
            continue;
        }
        const auto sampled = fp3d_mmd::sample_humanoid_motion( motions[i] );
        std::vector<std::pair<std::size_t, std::size_t>> mapping;
        for( std::size_t role = 0; role < sampled.roles.size(); ++role ) {
            const auto found = target.humanoid.find( sampled.roles[role] );
            if( found == target.humanoid.end() ) {
                continue;
            }
            const auto slot = std::find( animations.nodes.begin(), animations.nodes.end(), found->second );
            if( slot != animations.nodes.end() ) {
                mapping.emplace_back( role, slot - animations.nodes.begin() );
            }
        }
        if( mapping.empty() || sampled.frames.empty() ) {
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM VMD %s has no compatible sampled bones",
                         player_action_names[i].data() );
            continue;
        }
        fp3d_vrm::retargeted_clip clip;
        clip.duration = motions[i].duration;
        clip.loops = i != static_cast<unsigned>( player_action::death );
        clip.frames.reserve( sampled.frames.size() );
        std::vector<vec4> rest_rotations;
        rest_rotations.reserve( animations.nodes.size() );
        for( const auto node : animations.nodes ) {
            rest_rotations.push_back( target.nodes[node].rest_transform.rotation );
        }
        const auto hips = target.nodes[animations.hips].rest_transform.translation;
        for( const auto &sample : sampled.frames ) {
            fp3d_vrm::retargeted_pose pose{ rest_rotations, hips };
            for( const auto &[role, slot] : mapping ) {
                const auto &delta = sample[role].rotation;
                pose.rotations[slot] = fp3d_vrm::compose_rotation( pose.rotations[slot],
                                       { -delta[0], -delta[1], delta[2], delta[3] } );
                if( animations.nodes[slot] == animations.hips ) {
                    pose.hips_translation[1] += std::clamp( sample[role].translation[1] * .08f, -.25f, .25f );
                }
            }
            clip.frames.push_back( std::move( pose ) );
        }
        animations.clips[i] = std::move( clip );
        ++applied;
    }
    return applied;
}

mmd_action_player::mmd_action_player( std::shared_ptr<const model> resource,
                                      std::shared_ptr<const fp3d_vrm::retargeted_animations> shared,
                                      vmd_actions custom ) : common_pose_( resource ), shared_( std::move( shared ) ),
    custom_( std::move( custom ) ), evaluator_( resource->pmx, resource->pmx_rig )
{
    if( shared_ ) {
        controls_.reserve( shared_->nodes.size() + 6 );
        standing_chest_ = standing_chest_correction( *resource->pmx_rig );
        standing_arms_ = standing_arm_corrections( common_pose_, *shared_, standing_chest_ );
    }
    const auto hips = resource->humanoid.find( "hips" );
    const auto spine = resource->humanoid.find( "spine" );
    if( hips != resource->humanoid.end() && spine != resource->humanoid.end() ) {
        // Some PMX rigs put the pelvis and spine in separate branches below a waist bone.
        std::vector<bool> hip_ancestors( resource->nodes.size() );
        for( std::optional<std::size_t> node = hips->second; node; node = resource->nodes[*node].parent ) {
            hip_ancestors[*node] = true;
        }
        for( std::optional<std::size_t> node = spine->second; node; node = resource->nodes[*node].parent ) {
            if( hip_ancestors[*node] ) {
                motion_root_ = static_cast<std::uint32_t>( *node );
                break;
            }
        }
    }
}

const fp3d_mmd::rig_pose &mmd_action_player::evaluate( animation_sample sample, const face_view &face,
        std::uint64_t now, const fp3d_mmd::physics_frame &physics,
        const fp3d_vrm::retargeted_activities *activities, const activity_layers &layers )
{
    const auto &custom = custom_.at( static_cast<unsigned>( sample.action ) );
    evaluator_.use_motion( custom.source );
    const auto &model = *common_pose_.resource();
    controls_.clear();
    const float scale = model.pmx_rig->meters_per_unit;
    const auto set_bone = [&]( const std::uint32_t node, const vec4 &rotation,
    const std::optional<vec3> &translation, const float weight ) {
        fp3d_mmd::bone_control control;
        control.node = node;
        control.transform.rotation = pmx_rotation( rotation );
        control.weight = weight;
        control.rotation_only = true;
        controls_.push_back( control );
        if( translation ) {
            const auto &rest = model.nodes[node].rest_transform.translation;
            control.node = motion_root_.value_or( node );
            control.transform.translation = {
                ( ( *translation )[0] - rest[0] ) / scale,
                ( ( *translation )[1] - rest[1] ) / scale,
                ( rest[2] - ( *translation )[2] ) / scale
            };
            control.rotation_only = false;
            control.translation_only = true;
            controls_.push_back( control );
        }
    };
    bool use_leg_fk = shared_ && !custom.source;
    if( shared_ && !custom.source ) {
        fp3d_vrm::apply_player_animation( common_pose_, *shared_, sample );
        for( const auto node : shared_->nodes ) {
            const auto &pose = common_pose_.pose()[node];
            set_bone( node, pose.rotation, node == shared_->hips ? std::optional<vec3>( pose.translation ) :
                      std::nullopt, 1.f );
        }
        if( standing_chest_ && ( sample.action == player_action::idle || sample.action == player_action::walk ) ) {
            auto posture = *standing_chest_;
            posture.weight = sample.action == player_action::idle ? 1.f : .45f;
            controls_.push_back( posture );
        }
        if( sample.action == player_action::idle ) {
            controls_.insert( controls_.end(), standing_arms_.begin(), standing_arms_.end() );
        }
    }
    if( activities && sample.action != player_action::death ) {
        fp3d_vrm::visit_activity_pose( *activities, layers, [&]( const std::uint32_t node,
        const vec4 &rotation, const std::optional<vec3> &translation, const float weight ) {
            use_leg_fk = use_leg_fk || ( translation && weight >= .5f );
            set_bone( node, rotation, translation, weight );
        } );
    }
    expressions_.clear();
    const auto &slots = model.pmx_rig->expressions;
    const auto pose_expression = [&]( expression_semantic name, float weight ) {
        const auto slot = slots[static_cast<unsigned>( name )];
        if( slot && weight > 0.f ) {
            expressions_.push_back( { *slot, weight } );
        }
    };
    const bool dead = sample.action == player_action::death;
    if( face.head_pitch != 0.f && !dead && !face.sleeping ) {
        const auto pitch_joint = [&]( std::uint32_t node, float pitch ) {
            constexpr float half_radians = 3.14159265f / 360.f;
            const float tilt = -pitch * half_radians;
            controls_.push_back( { node, { { std::sin( tilt ), 0.f, 0.f, std::cos( tilt ) }, {} },
                                   true, true } );
        };
        auto torso = model.humanoid.find( "chest" );
        if( torso == model.humanoid.end() ) {
            torso = model.humanoid.find( "spine" );
        }
        const float aim_pitch = torso == model.humanoid.end() ? 0.f : aiming_body_pitch( layers, face.head_pitch );
        if( aim_pitch != 0.f ) {
            pitch_joint( torso->second, aim_pitch );
        }
        const auto head = model.humanoid.find( "head" );
        if( head != model.humanoid.end() ) {
            pitch_joint( head->second, std::clamp( face.head_pitch * .7f - aim_pitch, -35.f, 35.f ) );
        }
    }
    const float blink = blink_.sample( now, face.auto_blink, dead || face.sleeping );
    if( slots[static_cast<unsigned>( expression_semantic::blink )] ) {
        pose_expression( expression_semantic::blink, blink );
    } else {
        pose_expression( expression_semantic::blink_left, blink );
        pose_expression( expression_semantic::blink_right, blink );
    }
    pose_expression( expression_semantic::hurt, face.hurt );
    pose_expression( expression_semantic::sleep, face.sleeping ? 1.f : 0.f );
    pose_expression( expression_semantic::death, dead ? 1.f : 0.f );
    if( face.eye_tracking && face.target && !dead && !face.sleeping ) {
        const auto &p = *face.target;
        const float yaw = std::clamp( std::atan2( p[0], std::max( -p[2], .05f ) ), -.27f, .27f );
        const float pitch = std::clamp( std::atan2( p[1] - 1.55f, std::hypot( p[0], p[2] ) ), -.20f, .20f );
        bool bone_gaze = false;
        const auto look = fp3d_vrm::compose_rotation( { 0.f, -std::sin( yaw * .5f ), 0.f, std::cos( yaw * .5f ) },
                          { -std::sin( pitch * .5f ), 0.f, 0.f, std::cos( pitch * .5f ) } );
        for( const auto *eye : { "leftEye", "rightEye" } ) {
            const auto found = model.humanoid.find( eye );
            if( found != model.humanoid.end() ) {
                controls_.push_back( { found->second, { look, {} }, true, true } );
                bone_gaze = true;
            }
        }
        if( !bone_gaze ) {
            pose_expression( expression_semantic::look_left, -yaw / .27f );
            pose_expression( expression_semantic::look_right, yaw / .27f );
            pose_expression( expression_semantic::look_up, pitch / .20f );
            pose_expression( expression_semantic::look_down, -pitch / .20f );
        }
    }
    const float time = custom.source ? std::clamp( sample.time, 0.f, custom.duration ) : sample.time;
    return evaluator_.evaluate( time * 30.f, controls_, expressions_, physics, use_leg_fk );
}

const fp3d_mmd::rig_pose &mmd_action_player::evaluate( const playback_pose &playback, const face_view &face,
        std::uint64_t now, const secondary_view &secondary,
        const fp3d_vrm::retargeted_activities *activities, const activity_layers &layers )
{
    if( playback.changed && playback.fade < 1.f ) {
        transition_ = presented_;
    } else if( playback.fade >= 1.f ) {
        transition_.bones.clear();
        transition_.morph_weights.clear();
    }
    const auto elapsed = previous_tick_ && now >= *previous_tick_ ? now - *previous_tick_ : 0;
    const bool reset = !previous_tick_ || elapsed > 250 || secondary.relocated;
    previous_tick_ = now;
    constexpr float radians = 3.14159265f / 180.f;
    const auto c = std::cos( secondary.heading * radians );
    const auto s = std::sin( secondary.heading * radians );
    // Convert the scene's east/up/south vector to the PMX model's local axes.
    const auto &wind = secondary.wind;
    const fp3d_mmd::physics_frame physics{ { c * wind[0] + s * wind[2], 0.f, s * wind[0] - c * wind[2] },
        reset ? 0.f : elapsed * .001f, secondary.springs_enabled ? secondary.physics_quality : 0u, reset
    };
    presented_ = evaluate( playback.sample, face, now, physics, activities, layers );
    if( transition_.bones.size() == presented_.bones.size() ) {
        for( std::size_t i = 0; i < presented_.bones.size(); ++i ) {
            const auto &from = transition_.bones[i];
            auto &to = presented_.bones[i];
            to.rotation = fp3d_vrm::interpolate_rotation( from.rotation, to.rotation, playback.fade );
            for( unsigned axis = 0; axis < to.translation.size(); ++axis ) {
                to.translation[axis] = from.translation[axis] + playback.fade *
                                       ( to.translation[axis] - from.translation[axis] );
            }
        }
    }
    if( transition_.morph_weights.size() == presented_.morph_weights.size() ) {
        for( std::size_t i = 0; i < presented_.morph_weights.size(); ++i ) {
            const float from = transition_.morph_weights[i];
            presented_.morph_weights[i] = from + playback.fade * ( presented_.morph_weights[i] - from );
        }
    }
    return presented_;
}

void mmd_action_player::reset_physics_clock()
{
    previous_tick_.reset();
}

bool mmd_action_player::uses_vmd( player_action action ) const
{
    return custom_.at( static_cast<unsigned>( action ) ).source != nullptr;
}

float mmd_action_player::duration( player_action action ) const
{
    const auto index = static_cast<unsigned>( action );
    if( custom_.at( index ).source ) {
        return custom_[index].duration;
    }
    return shared_ ? shared_->clips[index].duration : 0.f;
}

} // namespace fp3d_player_model
