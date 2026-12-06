#include "fp3d_mmd_rig.h"

#include <chrono>
#include <mmd/physics.hpp>

#include <mmd/animation.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace fp3d_mmd
{
namespace
{
using vector3 = std::array<float, 3>;
using bone_index = std::unordered_map<std::string, std::uint32_t>;

std::string normalize_name( std::string_view name )
{
    std::string result;
    for( unsigned char ch : name ) {
        if( ch != ' ' && ch != '_' && ch != '-' && ch != '.' ) {
            result += static_cast<char>( ch >= 'A' && ch <= 'Z' ? ch + 'a' - 'A' : ch );
        }
    }
    return result;
}

vector3 cross( const vector3 &a, const vector3 &b )
{
    return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
}

std::optional<vector3> unit_axis( vector3 axis )
{
    const float length = std::hypot( axis[0], axis[1], axis[2] );
    if( !std::isfinite( length ) || length < 1.e-6f ) {
        return std::nullopt;
    }
    for( float &component : axis ) {
        component /= length;
    }
    return axis;
}

std::optional<std::array<vector3, 3>> local_basis( const mmd::PmxBone &bone )
{
    if( ( bone.flags & 0x0800 ) == 0 ) {
        return std::nullopt;
    }
    const auto x = unit_axis( bone.localAxisX );
    const auto y = x ? unit_axis( cross( bone.localAxisZ, *x ) ) : std::nullopt;
    if( x && y ) {
        return std::array<vector3, 3>{ *x, *y, cross( *x, *y ) };
    }
    return std::nullopt;
}

vector3 in_basis( const vector3 &value, const std::array<vector3, 3> &basis )
{
    vector3 result{};
    for( unsigned axis = 0; axis < value.size(); ++axis ) {
        for( unsigned component = 0; component < result.size(); ++component ) {
            result[component] += basis[axis][component] * value[axis];
        }
    }
    return result;
}
} // namespace

motion_clip parse_motion( std::string_view bytes )
{
    if( bytes.size() < 58 || bytes.size() > vmd_file_limit ) {
        throw std::runtime_error( "VMD size is outside its limits" );
    }
    std::istringstream input( std::string( bytes ), std::ios::binary );
    return normalize_motion( mmd::loadVmd( input ) );
}

motion_clip normalize_motion( mmd::VmdMotion motion )
{
    if( motion.bones.empty() && motion.morphs.empty() && motion.ik.empty() ) {
        throw std::runtime_error( "VMD has no character motion tracks" );
    }
    const auto bounded = []( float value ) {
        return std::isfinite( value ) && std::abs( value ) <= 1.0e6f;
    };
    for( const auto &key : motion.bones ) {
        if( !std::all_of( key.translation.begin(), key.translation.end(), bounded ) ||
            !std::all_of( key.rotation.begin(), key.rotation.end(), bounded ) ) {
            throw std::runtime_error( "VMD bone pose exceeds its numeric limits" );
        }
    }
    for( const auto &key : motion.morphs ) {
        if( !bounded( key.weight ) ) {
            throw std::runtime_error( "VMD morph weight exceeds its numeric limits" );
        }
    }
    motion.cameras.clear();
    motion.lights.clear();
    motion.shadows.clear();
    motion.lastFrame = 0;
    const auto update_end = [&]( const auto &keys ) {
        for( const auto &key : keys ) {
            motion.lastFrame = std::max( motion.lastFrame, key.frame );
        }
    };
    update_end( motion.bones );
    update_end( motion.morphs );
    update_end( motion.ik );
    const float duration = std::max( 1u, motion.lastFrame ) / 30.f;
    if( duration > 900.f ) {
        throw std::runtime_error( "VMD motion exceeds its duration limit" );
    }
    return { std::make_shared<const mmd::VmdMotion>( std::move( motion ) ), duration };
}

rig_description describe_rig( const mmd::PmxModel &model )
{
    rig_description result;
    result.bones.reserve( model.bones.size() );
    bone_index names;
    for( std::uint32_t i = 0; i < model.bones.size(); ++i ) {
        const auto &bone = model.bones[i];
        if( bone.parent < -1 || bone.parent >= static_cast<std::int32_t>( model.bones.size() ) ) {
            throw std::runtime_error( "PMX bone parent is out of range" );
        }
        bone_description item;
        item.name = bone.name;
        item.position = bone.position;
        if( bone.parent >= 0 ) {
            item.parent = static_cast<std::uint32_t>( bone.parent );
        }
        if( bone.flags & 0x0400 ) {
            item.fixed_axis = unit_axis( bone.fixedAxis );
        }
        item.local_basis = local_basis( bone );
        result.bones.push_back( std::move( item ) );
        if( ( bone.flags & 0x0020 ) == 0 ) {
            names.try_emplace( normalize_name( bone.name ), i );
            names.try_emplace( normalize_name( bone.englishName ), i );
        }
    }
    const auto bind = [&]( const std::string &semantic, const std::string &prefix,
    const std::string &side, std::initializer_list<std::string_view> aliases ) {
        for( const std::string_view alias : aliases ) {
            const std::string name = normalize_name( alias );
            const bool english = !alias.empty() && static_cast<unsigned char>( alias.front() ) < 128;
            auto found = names.find( ( english ? side : prefix ) + name );
            if( found == names.end() && english && !side.empty() ) {
                found = names.find( name + side.front() );
            }
            if( found != names.end() ) {
                result.humanoid.emplace( semantic, found->second );
                return;
            }
        }
    };
    bind( "hips", "", "", { "下半身", "腰", "骨盆", "hips", "pelvis", "センター", "中心" } );
    bind( "spine", "", "", { "上半身", "脊柱", "spine", "upperbody" } );
    bind( "chest", "", "", { "上半身2", "上半身２", "胸", "chest" } );
    bind( "upperChest", "", "", { "上半身3", "上半身３", "upperchest" } );
    bind( "neck", "", "", { "首", "頸", "颈", "neck" } );
    bind( "head", "", "", { "頭", "头", "head" } );
    // The numeric suffix is an authoring convention, not the hierarchy.
    // Some PMX exporters insert a newer torso bone below the earlier one.
    const auto is_ancestor = [&]( std::uint32_t ancestor, std::uint32_t child ) {
        auto parent = result.bones[child].parent;
        for( std::size_t steps = 0; parent && steps < result.bones.size(); ++steps ) {
            if( *parent == ancestor ) {
                return true;
            }
            parent = result.bones[*parent].parent;
        }
        return false;
    };
    const auto chest = result.humanoid.find( "chest" );
    const auto upper = result.humanoid.find( "upperChest" );
    if( chest != result.humanoid.end() && upper != result.humanoid.end() &&
        is_ancestor( upper->second, chest->second ) ) {
        std::swap( chest->second, upper->second );
    }
    for( const bool left : { true, false } ) {
        const std::string side = left ? "left" : "right";
        const std::string prefix = left ? "左" : "右";
        bind( side + "Shoulder", prefix, side, { "肩", "shoulder", "clavicle" } );
        bind( side + "UpperArm", prefix, side, { "腕", "上臂", "upperarm", "arm" } );
        bind( side + "LowerArm", prefix, side, { "ひじ", "肘", "前臂", "lowerarm", "forearm", "elbow" } );
        bind( side + "Hand", prefix, side, { "手首", "手腕", "hand", "wrist" } );
        bind( side + "UpperLeg", prefix, side, { "足", "大腿", "upperleg", "thigh" } );
        bind( side + "LowerLeg", prefix, side, { "ひざ", "膝", "小腿", "lowerleg", "calf", "knee" } );
        bind( side + "Foot", prefix, side, { "足首", "脚踝", "foot", "ankle" } );
        bind( side + "Toes", prefix, side, { "つま先", "脚趾", "toes", "toe" } );
        bind( side + "Eye", prefix, side, { "目", "眼", "eye" } );
        for( const auto &role : { side + "Foot", side + "Toes" } ) {
            const auto effector = result.humanoid.find( role );
            if( effector == result.humanoid.end() ) {
                continue;
            }
            for( std::size_t i = 0; i < model.bones.size(); ++i ) {
                if( model.bones[i].ikTarget == static_cast<std::int32_t>( effector->second ) ) {
                    result.leg_ik.push_back( i );
                }
            }
        }
    }
    using expression = fp3d_player_model::expression_semantic;
    const auto bind_morph = [&]( expression semantic, std::initializer_list<std::string_view> aliases ) {
        for( const auto alias : aliases ) {
            const auto normalized = normalize_name( alias );
            for( std::uint32_t i = 0; i < model.morphs.size(); ++i ) {
                const auto &morph = model.morphs[i];
                if( !morph.offsets.empty() && morph.type != 10 &&
                    ( normalize_name( morph.name ) == normalized || normalize_name( morph.englishName ) == normalized ) ) {
                    result.expressions[static_cast<unsigned>( semantic )] = i;
                    return;
                }
            }
        }
    };
    bind_morph( expression::blink, { "まばたき", "瞬き", "眨眼", "blink" } );
    bind_morph( expression::blink_left, { "ウィンク", "ウィンク左", "左眨眼", "blinkLeft" } );
    bind_morph( expression::blink_right, { "ウィンク右", "ウィンクＲ", "右眨眼", "blinkRight" } );
    bind_morph( expression::hurt, { "痛み", "受伤", "痛苦", "hurt", "pain" } );
    bind_morph( expression::sleep, { "睡眠", "眠り", "sleep" } );
    bind_morph( expression::death, { "死亡", "death" } );
    bind_morph( expression::look_left, { "左目線", "向左看", "lookLeft" } );
    bind_morph( expression::look_right, { "右目線", "向右看", "lookRight" } );
    bind_morph( expression::look_up, { "上目線", "向上看", "lookUp" } );
    bind_morph( expression::look_down, { "下目線", "向下看", "lookDown" } );

    float low = std::numeric_limits<float>::infinity();
    float high = -low;
    for( const auto &vertex : model.vertices ) {
        low = std::min( low, vertex.position[1] );
        high = std::max( high, vertex.position[1] );
    }
    const float height = high - low;
    if( std::isfinite( height ) && height > 1.e-4f ) {
        result.meters_per_unit = 1.7f / height;
    }
    for( const auto &mesh : mmd::buildSoftMeshes( model ) ) {
        result.soft_vertices.insert( result.soft_vertices.end(), mesh.vertices.begin(), mesh.vertices.end() );
    }
    std::ranges::sort( result.soft_vertices );
    result.physics_available = model.rigidBodies.size() <= 1024 && model.joints.size() <= 2048 &&
                               ( !model.rigidBodies.empty() || !result.soft_vertices.empty() );
    return result;
}

bool valid_cached_rig( const mmd::PmxModel &model, const rig_description &rig )
{
    if( rig.bones.size() != model.bones.size() || rig.humanoid.size() > 24 ||
        rig.leg_ik.size() > 4 * model.bones.size() || rig.soft_vertices.size() > 4096 ||
        ( model.softBodies.empty() && !rig.soft_vertices.empty() ) ||
        !std::isfinite( rig.meters_per_unit ) || rig.meters_per_unit <= 0.f ||
        rig.meters_per_unit > 17000.f ) {
        return false;
    }
    for( std::size_t i = 0; i < rig.bones.size(); ++i ) {
        const auto &bone = rig.bones[i];
        const auto &source = model.bones[i];
        const auto parent = bone.parent ? static_cast<std::int64_t>( *bone.parent ) : -1;
        if( parent != source.parent || ( bone.parent && *bone.parent >= rig.bones.size() ) ||
            bone.name != source.name || bone.position != source.position ||
            bone.local_basis != local_basis( source ) ||
            bone.fixed_axis != ( source.flags & 0x0400 ? unit_axis( source.fixedAxis ) : std::nullopt ) ) {
            return false;
        }
    }
    return std::all_of( rig.humanoid.begin(), rig.humanoid.end(), [&]( const auto &role ) {
        return role.second < model.bones.size() && !( model.bones[role.second].flags & 0x0020 );
    } ) && std::all_of( rig.leg_ik.begin(), rig.leg_ik.end(), [&]( const auto node ) {
        return node < model.bones.size() && model.bones[node].ikTarget >= 0 &&
               static_cast<std::size_t>( model.bones[node].ikTarget ) < model.bones.size();
    } ) && std::all_of( rig.expressions.begin(), rig.expressions.end(), [&]( const auto morph ) {
        return !morph || ( *morph < model.morphs.size() && !model.morphs[*morph].offsets.empty() &&
                           model.morphs[*morph].type != 10 );
    } ) && std::is_sorted( rig.soft_vertices.begin(), rig.soft_vertices.end() ) &&
           std::adjacent_find( rig.soft_vertices.begin(), rig.soft_vertices.end() ) == rig.soft_vertices.end() &&
           ( rig.soft_vertices.empty() || rig.soft_vertices.back() < model.vertices.size() ) &&
           rig.physics_available == ( model.rigidBodies.size() <= 1024 && model.joints.size() <= 2048 &&
                                      ( !model.rigidBodies.empty() || !rig.soft_vertices.empty() ) );
}

humanoid_motion sample_humanoid_motion( const motion_clip &motion )
{
    humanoid_motion result;
    constexpr unsigned max_samples = 1801;
    if( !motion.source || motion.duration <= 0.f || motion.duration > 60.f ) {
        return result;
    }
    mmd::PmxModel reference;
    bone_index keys;
    for( const auto &key : motion.source->bones ) {
        if( !key.name.empty() && keys.try_emplace( key.name, reference.bones.size() ).second ) {
            if( reference.bones.size() >= 512 ) {
                return result;
            }
            mmd::PmxBone bone;
            bone.name = key.name;
            reference.bones.push_back( std::move( bone ) );
        }
    }
    const auto rig = describe_rig( reference );
    if( rig.humanoid.empty() ) {
        return result;
    }
    std::vector<std::uint32_t> indexes;
    for( const auto &[role, index] : rig.humanoid ) {
        result.roles.push_back( role );
        indexes.push_back( index );
    }
    mmd::MmdAnimator animator( reference );
    animator.setMotion( motion.source.get() );
    mmd::AnimatedModelFrame pose;
    const auto count = std::min( max_samples, static_cast<unsigned>( std::ceil( motion.duration * 30.f ) ) + 1 );
    result.frames.reserve( count );
    for( unsigned frame = 0; frame < count; ++frame ) {
        animator.evaluateInto( pose, static_cast<float>( frame ), 0.f, true, {},
                               mmd::VertexOutput::omitUnchangedGpu );
        auto &sample = result.frames.emplace_back();
        sample.reserve( indexes.size() );
        for( const auto index : indexes ) {
            const auto &bone = pose.bones.at( index );
            sample.push_back( { bone.rotation, bone.translation } );
        }
    }
    return result;
}

struct pose_evaluator::state {
    state( std::shared_ptr<const mmd::PmxModel> source, std::shared_ptr<const rig_description> description ) :
        model( std::move( source ) ), rig( std::move( description ) ), animator( *model ) {}

    std::shared_ptr<const mmd::PmxModel> model;
    std::shared_ptr<const rig_description> rig;
    std::shared_ptr<const mmd::VmdMotion> motion;
    std::unique_ptr<mmd::MmdPhysics> physics;
    unsigned physics_quality = 0;
    float physics_elapsed = 0.f;
    mmd::MmdAnimator animator;
    mmd::AnimatedModelFrame evaluated;
    std::vector<mmd::SoftVertex> soft_vertices;
    std::vector<mmd::BoneControl> controls;
    std::vector<mmd::MorphOverride> morphs;
    rig_pose pose;
};

pose_evaluator::pose_evaluator( std::shared_ptr<const mmd::PmxModel> model,
                                std::shared_ptr<const rig_description> rig )
{
    if( !model || !rig || model->bones.size() != rig->bones.size() ) {
        throw std::invalid_argument( "PMX pose evaluation requires a matching model and rig" );
    }
    state_ = std::make_unique<state>( std::move( model ), std::move( rig ) );
}

pose_evaluator::~pose_evaluator() = default;

void pose_evaluator::use_motion( std::shared_ptr<const mmd::VmdMotion> motion )
{
    if( state_->motion != motion ) {
        state_->animator.setMotion( motion.get() );
        state_->motion = std::move( motion );
    }
}

const rig_pose &pose_evaluator::evaluate( float frame, const std::vector<bone_control> &controls,
        const std::vector<morph_control> &morphs, const physics_frame &physics, bool use_leg_fk )
{
    auto &state = *state_;
    const unsigned quality = state.rig->physics_available ? std::min( physics.quality, 3u ) : 0u;
    const float unit = std::max( state.rig->meters_per_unit, .005f );
    if( state.physics_quality != quality ) {
        state.animator.setPhysics( nullptr );
        state.physics.reset();
        state.physics_quality = quality;
        state.physics_elapsed = 0.f;
        if( quality ) {
            mmd::PhysicsSettings settings;
            settings.solverIterations = 3 + 2 * quality;
            settings.fixedTimeStep = 1.f / ( quality == 1 ? 30.f : quality == 2 ? 60.f : 90.f );
            settings.collectContactDiagnostics = false;
            state.physics = std::make_unique<mmd::MmdPhysics>( *state.model, settings );
            state.animator.setPhysics( state.physics.get(), true, .18f / unit );
        }
    }
    float simulated = 0.f;
    if( state.physics ) {
        if( physics.reset ) {
            state.animator.setPhysics( state.physics.get(), true, .18f / unit );
            state.physics_elapsed = 0.f;
        }
        const float fixed_step = 1.f / ( quality == 1 ? 30.f : quality == 2 ? 60.f : 90.f );
        state.physics_elapsed = std::min( fixed_step * 2.f, state.physics_elapsed + physics.seconds );
        // Accumulate wall time independently of the sampled animation frame and loop boundaries.
        if( state.physics_elapsed >= fixed_step ) {
            simulated = fixed_step;
            state.physics_elapsed -= fixed_step;
        }
        state.physics->setGravity( { physics.wind[0] * 1.8f / unit, -9.81f / unit,
                                     physics.wind[2] * 1.8f / unit } );
    }
    state.controls.clear();
    for( const auto &control : controls ) {
        const auto &bone = state.rig->bones.at( control.node );
        auto translation = control.transform.translation;
        const auto &rotation = control.transform.rotation;
        vector3 axis{ rotation[0], rotation[1], rotation[2] };
        if( control.use_local_basis && bone.local_basis ) {
            translation = in_basis( translation, *bone.local_basis );
            axis = in_basis( axis, *bone.local_basis );
        }
        if( bone.fixed_axis ) {
            const auto &fixed = *bone.fixed_axis;
            const float twist = axis[0] * fixed[0] + axis[1] * fixed[1] + axis[2] * fixed[2];
            axis = { fixed[0] * twist, fixed[1] * twist, fixed[2] * twist };
        }
        state.controls.push_back( { control.node, translation, { axis[0], axis[1], axis[2], rotation[3] },
                                    control.additive, control.weight, control.rotation_only,
                                    control.translation_only } );
    }
    state.morphs.clear();
    for( const auto &morph : morphs ) {
        if( morph.index < state.model->morphs.size() && std::isfinite( morph.weight ) ) {
            state.morphs.push_back( { morph.index, morph.weight } );
        }
    }
    const auto begin = std::chrono::steady_clock::now();
    const auto excluded_ik = use_leg_fk ? std::span<const std::size_t>( state.rig->leg_ik ) :
                             std::span<const std::size_t>();
    state.animator.evaluateInto( state.evaluated, frame, simulated, true, state.morphs,
                                 mmd::VertexOutput::omitUnchangedGpu, state.controls, excluded_ik );
    state.pose.physics_ms = state.physics ? std::chrono::duration<float, std::milli>(
                                std::chrono::steady_clock::now() - begin ).count() : 0.f;
    state.pose.physics_bodies = state.physics ? state.physics->bodyCount() : 0;
    state.pose.physics_joints = state.physics ? state.physics->jointCount() : 0;
    state.pose.physics_soft_bodies = state.physics ? state.physics->softBodyCount() : 0;
    state.pose.physics_steps = state.physics ? state.physics->stepStats().substeps : 0;
    state.pose.soft_vertices.clear();
    if( state.physics && state.pose.physics_soft_bodies ) {
        state.physics->readSoftVertices( state.soft_vertices );
        const auto &slots = state.rig->soft_vertices;
        for( const auto &vertex : state.soft_vertices ) {
            const auto found = std::ranges::lower_bound( slots, vertex.vertex );
            if( found != slots.end() && *found == vertex.vertex ) {
                state.pose.soft_vertices.push_back( { static_cast<std::uint32_t>( found - slots.begin() ),
                                                      vertex.position, vertex.normal } );
            }
        }
    }
    state.pose.bones.resize( state.evaluated.bones.size() );
    const auto finite = []( float value ) { return std::isfinite( value ); };
    for( std::size_t i = 0; i < state.pose.bones.size(); ++i ) {
        const auto &bone = state.evaluated.bones[i];
        if( !std::ranges::all_of( bone.rotation, finite ) || !std::ranges::all_of( bone.translation, finite ) ) {
            throw std::runtime_error( "PMX pose contains a non-finite bone transform" );
        }
        state.pose.bones[i] = { bone.rotation, bone.translation };
    }
    const auto ik = state.animator.ikEvaluationStats();
    const auto weights = state.animator.effectiveMorphWeights();
    state.pose.morph_weights.assign( weights.begin(), weights.end() );
    state.pose.materials.clear();
    for( const auto &material : state.evaluated.materials ) {
        state.pose.materials.push_back( { material.diffuse, material.edgeColor, material.textureMultiply,
                                          material.textureAdd, material.sphereMultiply, material.sphereAdd,
                                          material.toonMultiply, material.toonAdd, material.edgeSize } );
    }
    state.pose.ik_steps = ik.linkSteps;
    state.pose.ik_budget_exceeded = ik.budgetExceeded;
    return state.pose;
}
} // namespace fp3d_mmd
