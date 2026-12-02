#pragma once
#ifndef CATA_SRC_FP3D_VRM_CACHE_FIELDS_H
#define CATA_SRC_FP3D_VRM_CACHE_FIELDS_H

#include <tuple>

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
