#pragma once
#ifndef CATA_SRC_FP3D_VRM_CACHE_FIELDS_H
#define CATA_SRC_FP3D_VRM_CACHE_FIELDS_H

#include <tuple>

#include <mmd/pmx.hpp>
#include <mmd/vmd.hpp>

#include "fp3d_mmd_rig.h"
#include "fp3d_vrm_catalog.h"
#include "fp3d_vrm_model.h"
#include "fp3d_vrm_retarget.h"

namespace fp3d_vrm::detail
{

// Records have an explicit field order. Padding, pointers and handles never
// enter the disk representation. Bump the cache schema when this list changes.
#define VRM_CACHE_FIELDS( Type, ... ) \
    template<> struct serialized_fields<Type> { \
        static constexpr auto members = std::make_tuple( __VA_ARGS__ ); \
    }

VRM_CACHE_FIELDS( thumbnail_range, &thumbnail_range::offset, &thumbnail_range::size );
VRM_CACHE_FIELDS( catalog_entry, &catalog_entry::name, &catalog_entry::authors, &catalog_entry::version,
                  &catalog_entry::format, &catalog_entry::humanoid, &catalog_entry::expressions,
                  &catalog_entry::look_at, &catalog_entry::spring_bones, &catalog_entry::thumbnail,
                  &catalog_entry::error, &catalog_entry::file_signature );
VRM_CACHE_FIELDS( node_transform, &node_transform::translation, &node_transform::rotation,
                  &node_transform::scale );
VRM_CACHE_FIELDS( retargeted_pose, &retargeted_pose::rotations, &retargeted_pose::hips_translation );
VRM_CACHE_FIELDS( retargeted_clip, &retargeted_clip::duration, &retargeted_clip::loops, &retargeted_clip::frames );
VRM_CACHE_FIELDS( retargeted_animations, &retargeted_animations::hips, &retargeted_animations::nodes,
                  &retargeted_animations::clips );
VRM_CACHE_FIELDS( retargeted_activity_bank, &retargeted_activity_bank::hips,
                  &retargeted_activity_bank::nodes, &retargeted_activity_bank::upper_body,
                  &retargeted_activity_bank::clips );
VRM_CACHE_FIELDS( mmd::VmdBoneKey, &mmd::VmdBoneKey::name, &mmd::VmdBoneKey::frame,
                  &mmd::VmdBoneKey::translation, &mmd::VmdBoneKey::rotation,
                  &mmd::VmdBoneKey::interpolation, &mmd::VmdBoneKey::physics );
VRM_CACHE_FIELDS( mmd::VmdMorphKey, &mmd::VmdMorphKey::name, &mmd::VmdMorphKey::frame,
                  &mmd::VmdMorphKey::weight );
VRM_CACHE_FIELDS( mmd::VmdIkState, &mmd::VmdIkState::name, &mmd::VmdIkState::enabled );
VRM_CACHE_FIELDS( mmd::VmdIkKey, &mmd::VmdIkKey::frame, &mmd::VmdIkKey::visible, &mmd::VmdIkKey::states );
VRM_CACHE_FIELDS( mmd::VmdMotion, &mmd::VmdMotion::modelName, &mmd::VmdMotion::bones,
                  &mmd::VmdMotion::morphs, &mmd::VmdMotion::ik );
VRM_CACHE_FIELDS( fp3d_mmd::bone_description, &fp3d_mmd::bone_description::name,
                  &fp3d_mmd::bone_description::parent, &fp3d_mmd::bone_description::position,
                  &fp3d_mmd::bone_description::fixed_axis, &fp3d_mmd::bone_description::local_basis );
VRM_CACHE_FIELDS( fp3d_mmd::rig_description, &fp3d_mmd::rig_description::bones,
                  &fp3d_mmd::rig_description::humanoid, &fp3d_mmd::rig_description::leg_ik,
                  &fp3d_mmd::rig_description::expressions, &fp3d_mmd::rig_description::meters_per_unit,
                  &fp3d_mmd::rig_description::physics_available, &fp3d_mmd::rig_description::soft_vertices );
VRM_CACHE_FIELDS( fp3d_mmd::draw_topology, &fp3d_mmd::draw_topology::source_vertices,
                  &fp3d_mmd::draw_topology::indices );
VRM_CACHE_FIELDS( mmd::PmxFormat, &mmd::PmxFormat::textEncoding, &mmd::PmxFormat::vertexIndexSize,
                  &mmd::PmxFormat::textureIndexSize, &mmd::PmxFormat::materialIndexSize,
                  &mmd::PmxFormat::boneIndexSize, &mmd::PmxFormat::morphIndexSize,
                  &mmd::PmxFormat::rigidBodyIndexSize );
VRM_CACHE_FIELDS( mmd::PmxMetadata, &mmd::PmxMetadata::version, &mmd::PmxMetadata::modelName,
                  &mmd::PmxMetadata::englishName, &mmd::PmxMetadata::comment,
                  &mmd::PmxMetadata::englishComment, &mmd::PmxMetadata::vertexCount,
                  &mmd::PmxMetadata::textEncoding, &mmd::PmxMetadata::additionalUvCount );
VRM_CACHE_FIELDS( mmd::PmxTexture, &mmd::PmxTexture::storedPath );
VRM_CACHE_FIELDS( mmd::PmxMaterial, &mmd::PmxMaterial::name, &mmd::PmxMaterial::englishName,
                  &mmd::PmxMaterial::diffuse, &mmd::PmxMaterial::specular, &mmd::PmxMaterial::shininess,
                  &mmd::PmxMaterial::ambient, &mmd::PmxMaterial::drawFlags, &mmd::PmxMaterial::edgeColor,
                  &mmd::PmxMaterial::edgeSize, &mmd::PmxMaterial::textureIndex,
                  &mmd::PmxMaterial::sphereTextureIndex, &mmd::PmxMaterial::sphereMode,
                  &mmd::PmxMaterial::toonMode, &mmd::PmxMaterial::toonTextureIndex, &mmd::PmxMaterial::memo,
                  &mmd::PmxMaterial::indexCount );
VRM_CACHE_FIELDS( mmd::PmxIkLink, &mmd::PmxIkLink::bone, &mmd::PmxIkLink::limited, &mmd::PmxIkLink::minimum,
                  &mmd::PmxIkLink::maximum );
VRM_CACHE_FIELDS( mmd::PmxBone, &mmd::PmxBone::name, &mmd::PmxBone::englishName, &mmd::PmxBone::position,
                  &mmd::PmxBone::parent, &mmd::PmxBone::deformLayer, &mmd::PmxBone::flags,
                  &mmd::PmxBone::tailOffset, &mmd::PmxBone::tailBone, &mmd::PmxBone::inheritParent,
                  &mmd::PmxBone::inheritRatio, &mmd::PmxBone::fixedAxis, &mmd::PmxBone::localAxisX,
                  &mmd::PmxBone::localAxisZ, &mmd::PmxBone::externalParentKey, &mmd::PmxBone::ikTarget,
                  &mmd::PmxBone::ikLoopCount, &mmd::PmxBone::ikLimitAngle, &mmd::PmxBone::ikLinks );
VRM_CACHE_FIELDS( mmd::PmxDisplayItem, &mmd::PmxDisplayItem::bone, &mmd::PmxDisplayItem::index );
VRM_CACHE_FIELDS( mmd::PmxDisplayFrame, &mmd::PmxDisplayFrame::name, &mmd::PmxDisplayFrame::englishName,
                  &mmd::PmxDisplayFrame::special, &mmd::PmxDisplayFrame::items );
VRM_CACHE_FIELDS( mmd::PmxRigidBody, &mmd::PmxRigidBody::name, &mmd::PmxRigidBody::englishName,
                  &mmd::PmxRigidBody::bone, &mmd::PmxRigidBody::group, &mmd::PmxRigidBody::collisionMask,
                  &mmd::PmxRigidBody::shape, &mmd::PmxRigidBody::size, &mmd::PmxRigidBody::position,
                  &mmd::PmxRigidBody::rotation, &mmd::PmxRigidBody::mass, &mmd::PmxRigidBody::linearDamping,
                  &mmd::PmxRigidBody::angularDamping, &mmd::PmxRigidBody::restitution,
                  &mmd::PmxRigidBody::friction, &mmd::PmxRigidBody::mode, &mmd::PmxRigidBody::physicsEnabled );
VRM_CACHE_FIELDS( mmd::PmxJoint, &mmd::PmxJoint::name, &mmd::PmxJoint::englishName, &mmd::PmxJoint::type,
                  &mmd::PmxJoint::bodyA, &mmd::PmxJoint::bodyB, &mmd::PmxJoint::position,
                  &mmd::PmxJoint::rotation, &mmd::PmxJoint::translationMinimum,
                  &mmd::PmxJoint::translationMaximum, &mmd::PmxJoint::rotationMinimum,
                  &mmd::PmxJoint::rotationMaximum, &mmd::PmxJoint::translationSpring,
                  &mmd::PmxJoint::rotationSpring, &mmd::PmxJoint::physicsEnabled );
VRM_CACHE_FIELDS( mmd::PmxSoftBodyAnchor, &mmd::PmxSoftBodyAnchor::rigidBody, &mmd::PmxSoftBodyAnchor::vertex,
                  &mmd::PmxSoftBodyAnchor::nearMode );
VRM_CACHE_FIELDS( mmd::PmxSoftBody, &mmd::PmxSoftBody::name, &mmd::PmxSoftBody::englishName,
                  &mmd::PmxSoftBody::shape, &mmd::PmxSoftBody::material, &mmd::PmxSoftBody::group,
                  &mmd::PmxSoftBody::collisionMask, &mmd::PmxSoftBody::flags,
                  &mmd::PmxSoftBody::bendingLinkDistance, &mmd::PmxSoftBody::clusterCount,
                  &mmd::PmxSoftBody::totalMass, &mmd::PmxSoftBody::collisionMargin,
                  &mmd::PmxSoftBody::aeroModel, &mmd::PmxSoftBody::config, &mmd::PmxSoftBody::cluster,
                  &mmd::PmxSoftBody::iteration, &mmd::PmxSoftBody::materialConfig, &mmd::PmxSoftBody::anchors,
                  &mmd::PmxSoftBody::pinnedVertices );
VRM_CACHE_FIELDS( model_node, &model_node::parent, &model_node::rest_transform, &model_node::name,
                  &model_node::matrix, &model_node::mesh, &model_node::skin, &model_node::morph_weights );
VRM_CACHE_FIELDS( vertex, &vertex::position, &vertex::normal, &vertex::tangent,
                  &vertex::uv, &vertex::color, &vertex::joints, &vertex::weights );
VRM_CACHE_FIELDS( morph_target, &morph_target::positions, &morph_target::normals, &morph_target::tangents );
VRM_CACHE_FIELDS( primitive, &primitive::vertices, &primitive::indices, &primitive::morphs,
                  &primitive::material, &primitive::normals, &primitive::tangents, &primitive::skinned );
VRM_CACHE_FIELDS( mesh, &mesh::primitives, &mesh::weights, &mesh::morph_names );
VRM_CACHE_FIELDS( skin, &skin::joints, &skin::inverse_bind, &skin::skeleton );
VRM_CACHE_FIELDS( image_rgba, &image_rgba::width, &image_rgba::height, &image_rgba::rgba );
VRM_CACHE_FIELDS( texture_sampler, &texture_sampler::min_filter, &texture_sampler::mag_filter,
                  &texture_sampler::wrap_s, &texture_sampler::wrap_t );
VRM_CACHE_FIELDS( texture, &texture::image, &texture::sampler );
VRM_CACHE_FIELDS( texture_binding, &texture_binding::texture, &texture_binding::tex_coord,
                  &texture_binding::offset, &texture_binding::scale, &texture_binding::rotation,
                  &texture_binding::strength );
VRM_CACHE_FIELDS( toon_material, &toon_material::shade_color, &toon_material::shade_texture,
                  &toon_material::shading_shift, &toon_material::shading_shift_texture,
                  &toon_material::shading_toony, &toon_material::gi_equalization,
                  &toon_material::matcap_factor, &toon_material::matcap_texture, &toon_material::rim_color,
                  &toon_material::rim_texture, &toon_material::rim_lighting_mix,
                  &toon_material::rim_fresnel_power, &toon_material::rim_lift, &toon_material::outline,
                  &toon_material::outline_width, &toon_material::outline_width_texture,
                  &toon_material::outline_color, &toon_material::outline_lighting_mix,
                  &toon_material::uv_animation_mask, &toon_material::uv_scroll,
                  &toon_material::uv_rotation, &toon_material::legacy_outline_distance );
VRM_CACHE_FIELDS( material, &material::name, &material::base_color, &material::emissive,
                  &material::emissive_strength, &material::metallic, &material::roughness,
                  &material::alpha_cutoff, &material::alpha, &material::two_sided, &material::cull_front,
                  &material::transparent_depth_write, &material::render_queue_offset, &material::unlit,
                  &material::base, &material::normal, &material::emission, &material::metallic_roughness,
                  &material::occlusion, &material::toon );
VRM_CACHE_FIELDS( morph_bind, &morph_bind::node, &morph_bind::target, &morph_bind::weight );
VRM_CACHE_FIELDS( color_bind, &color_bind::material, &color_bind::property, &color_bind::target );
VRM_CACHE_FIELDS( uv_bind, &uv_bind::material, &uv_bind::scale, &uv_bind::offset );
VRM_CACHE_FIELDS( expression, &expression::morphs, &expression::colors, &expression::texture_transforms,
                  &expression::binary, &expression::blink, &expression::look_at, &expression::mouth );
VRM_CACHE_FIELDS( angle_range, &angle_range::input_max, &angle_range::output_scale, &angle_range::curve );
VRM_CACHE_FIELDS( look_at, &look_at::use_expressions, &look_at::head_offset, &look_at::horizontal_inner,
                  &look_at::horizontal_outer, &look_at::vertical_up, &look_at::vertical_down, &look_at::anchor );
VRM_CACHE_FIELDS( collider, &collider::node, &collider::offset, &collider::radius, &collider::tail );
VRM_CACHE_FIELDS( spring_joint, &spring_joint::node, &spring_joint::hit_radius, &spring_joint::stiffness,
                  &spring_joint::gravity_power, &spring_joint::gravity_direction, &spring_joint::drag );
VRM_CACHE_FIELDS( spring, &spring::joints, &spring::colliders, &spring::center, &spring::legacy_leaf );
VRM_CACHE_FIELDS( constraint, &constraint::destination, &constraint::source, &constraint::kind,
                  &constraint::axis, &constraint::weight );
VRM_CACHE_FIELDS( model_metadata, &model_metadata::name, &model_metadata::version,
                  &model_metadata::authors, &model_metadata::license );
VRM_CACHE_FIELDS( model, &model::format, &model::orientation_to_vrm1, &model::metadata,
                  &model::nodes, &model::scene_roots, &model::node_order, &model::meshes, &model::skins,
                  &model::images, &model::textures, &model::materials, &model::humanoid, &model::expressions,
                  &model::gaze, &model::colliders, &model::springs, &model::constraints );
#undef VRM_CACHE_FIELDS

} // namespace fp3d_vrm::detail

#endif // CATA_SRC_FP3D_VRM_CACHE_FIELDS_H
