#pragma once
#ifndef CATA_SRC_FP3D_GPU_WORLD_QA_H
#define CATA_SRC_FP3D_GPU_WORLD_QA_H

// Migration evidence only. Draw selected terrain geometry from a real
// snapshot, using the genuine game's colour atlas. Never replace the actual
// world, enable incomplete gameplay, or run readbacks in normal rendering.
#include <bitset>
#include "cached_options.h"
#include "fp3d_sprite_walk.h"
#include "fp3d_creature_motion.h"
#include "fp3d_evolution.h"
#include "fp3d_camera.h"
#include "fp3d_camera_coverage.h"
#include "fp3d_compositor.h"
#include "fp3d_base_light.h"
#include "fp3d_weather.h"
#include "fp3d_cell_index.h"
#include "fp3d_terrain_worker.h"
#include "fp3d_scene.h"
#include "fp3d_pit.h"
#include "fp3d_ramp.h"
#include "fp3d_snapshot.h"
#include "fp3d_item_float.h"
#include "fp3d_model_profile.h"
#include "fp3d_udp_plants.h"
#include "fp3d_udp_geometry.h"
#include "fp3d_regression.h"
#include "fp3d_gpu_timestamps.h"
#include "fp3d_materials.h"
#include "fp3d_monster_hit.h"
#include "tile_variation.h"
#include "fp3d_player_hit.h"
#include "fp3d_horizons.h"
#include "fp3d_gpu_textured.h"
#include "fp3d_gpu_sky.h"
#include "fp3d_gpu_projectile_fx.h"
#include "fp3d_projectile_fx_shaders.inc"
#include "fp3d_gpu_pbr_atlas.h"
#include "fp3d_gpu_occlusion.h"
#include "fp3d_iris_frustum_compute.inc"
#include "fp3d_gpu_presentation.h"
#include "fp3d_upscale_gpu.h"
#include "fp3d_upscale_backend.h"
#include "fp3d_framegen_present.h"
#include "fp3d_player_renderer.h"
#include "fp3d_vrm_secondary.h"
#include "fp3d_geometry_curved.h"
#include "fp3d_wooden_mannequin.h"
#include "fp3d_stone.h"
#include "fp3d_model_mesh_cache.h"
#include "fp3d_gpu_instance_pages.h"
#include "fp3d_gpu_pane_order.h"
#include "fp3d_gpu_terrain_compute.h"
#include "fp3d_shore_cache.h"
#include "fp3d_structure_geometry.h"
#include "fp3d_vehicle_roof_visibility.h"
#include "fp3d_local_lights.h"
#include "fp3d_iris_frame.h"
#include "fp3d_iris_gpu_graph.h"
#include "fp3d_iris_gpu_images.h"
#include "fp3d_iris_layout.h"
#include "fp3d_iris_materials.h"
#include "fp3d_iris_material_route.h"
#include "fp3d_iris_model_receivers.h"
#include "fp3d_iris_block_light.h"
#include "fp3d_iris_gpu_light.h"
#include "fp3d_iris_scene_post.h"
#include "fp3d_iris_stage_trace.h"
#include "fp3d_gpu_base_shaders.inc"
#include "debug.h"
#include <chrono>
#include <iterator>
#include <limits>
#include <map>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <memory>

namespace fp3d_gpu_world_qa
{
using kind = fp3d_snapshot::terrain_kind;
using iris_caster = fp3d_shaderpacks::iris_shadow_caster;

inline bool iris_world_shadow_casts( const fp3d_iris::shadow_participants &policy, iris_caster caster,
                                    bool player = false )
{
    if( player ) {
        return policy.player;
    }
    return ( caster != iris_caster::entity || policy.entities ) &&
           ( caster != iris_caster::block || policy.block_entities );
}
enum class shape {
    floor, capped_wall, open_wall, ramp, door, window, glass_shards, curtain, stairs, pad,
    landscape_ground, landscape_facade, landscape_facade_tiled, plant, grass, furniture,
    furniture_glass, furniture_light_head, kiln_fire, water, ceiling, radio_tower,
    built_terrain, fence, chain_gate, glass_barrier, barrier_pane, climb, stair_stringers, obstacle, pit
};
enum class reflective_surface { none, water_shallow, water_deep, asphalt, concrete };
inline constexpr float shallow_water_depth = .35f;
inline constexpr float deep_water_depth = .95f;
inline constexpr float visible_terrain_tint = .9f;
inline constexpr float occluded_terrain_tint = .23f;
using fp3d_materials::clear_glass_opacity;
inline constexpr std::array<float, 4> pickup_edge_color{ 1.f, .70f, .19f, 1.f };

struct model_key {
    shape type;
    float param_x = 0;
    float param_y = 0;
    float building_height = 0;
    kind door_kind = kind::floor;
    bool upper_floor = false;
    unsigned quarter_turns = 0;
    int stair_rows = 1;
    int stair_south = 0;
    std::string furniture_id{};
    fp3d_furniture::kind furniture_shape = fp3d_furniture::kind::table;
    reflective_surface surface = reflective_surface::none;
    bool water_sky = false;
    bool open_structure = false;
    std::string terrain_id{};
    unsigned fence_links = 0;
    unsigned bed_links = 0;
    unsigned wall_hidden_sides = 0;
    bool wall_camera_safe = false;
    bool glass_door = false;
    float door_swing = 0.f;
    int door_partner_side = 0;
    bool blueprint = false;
    bool metal_deck = false;
    std::optional<int> iris_terrain_material{};
    bool iris_terrain_solid = false;
    std::optional<int> iris_water_material{};
    std::optional<int> iris_glass_material{};
    bool clear_glass = false;
    enum class shore_geometry { shared, native_fill, iris_bed, native_wall, iris_wall };
    shore_geometry shore = shore_geometry::shared;
    bool iris_overhead_occluded = false;
    bool iris_plant_exposed = false;
    bool iris_landscape_exterior = false;
    bool iris_distant_flat_surface = false;
    bool horizons = false;
    unsigned dh_material = 0;
    bool native_transparent_water = false;
    std::string plant_art{}; // empty retains the original flat/tree geometry

    bool operator<( const model_key &other ) const {
        return std::tie( type, param_x, param_y, building_height, door_kind, upper_floor, quarter_turns,
                         stair_rows, stair_south, furniture_id, furniture_shape, surface, water_sky, open_structure,
                         terrain_id, fence_links, bed_links, wall_hidden_sides, wall_camera_safe, glass_door, door_swing,
                         door_partner_side, blueprint, metal_deck,
                         iris_terrain_material, iris_terrain_solid, iris_water_material, iris_glass_material,
                         clear_glass, shore,
                         iris_overhead_occluded, iris_plant_exposed, iris_landscape_exterior,
                         iris_distant_flat_surface, horizons, dh_material, native_transparent_water, plant_art ) <
               std::tie( other.type, other.param_x, other.param_y, other.building_height,
                         other.door_kind, other.upper_floor,
                         other.quarter_turns, other.stair_rows, other.stair_south, other.furniture_id,
                         other.furniture_shape, other.surface, other.water_sky, other.open_structure,
                         other.terrain_id, other.fence_links, other.bed_links, other.wall_hidden_sides,
                         other.wall_camera_safe, other.glass_door, other.door_swing,
                         other.door_partner_side, other.blueprint, other.metal_deck, other.iris_terrain_material,
                         other.iris_terrain_solid, other.iris_water_material, other.iris_glass_material,
                         other.clear_glass, other.shore,
                         other.iris_overhead_occluded, other.iris_plant_exposed, other.iris_landscape_exterior,
                         other.iris_distant_flat_surface, other.horizons, other.dh_material, other.native_transparent_water, other.plant_art );
    }
};

enum class pane_shape : unsigned { window, turned_window, full_glass, turned_glass, open_glass_in, open_glass_out,
                                   turned_open_glass_in, turned_open_glass_out, skylight };

struct sorted_pane {
    pane_shape type;
    float distance_squared;
    fp3d_gpu::mesh_instance instance;
    std::optional<int> iris_material;
    bool clear_glass = false;
};

struct batch {
    Uint32 first_index;
    Uint32 index_count;
    Uint32 first_instance;
    Uint32 instance_count;
    bool resident = false;
    bool paged_instances = false;
    bool iris_water = false;
    std::optional<int> iris_terrain_material{};
    bool iris_terrain_solid = false;
    iris_caster shadow_caster = iris_caster::unclassified;
    std::optional<int> iris_model_id{};
    int iris_item_id = -1;
    bool iris_basic = false;
    bool iris_weather = false;
    model_key::shore_geometry shore = model_key::shore_geometry::shared;
    bool iris_overhead_occluded = false;
    std::optional<int> iris_glass_material{};
    std::optional<std::uint8_t> iris_glass_light{};
    bool clear_glass = false;
    bool iris_plant_exposed = false;
    float iris_plant_height = 0.f;
    bool actor_roof_occluder = false;
    bool iris_wall_face_light = false;
    bool iris_slab_face_light = false;
    bool iris_ground_decal = false;
    bool iris_landscape_exterior = false;
    bool iris_distant_flat_surface = false;
    bool distant_foliage = false;
    std::optional<fp3d_iris::material_class> material_class{};
    bool horizons = false;
    unsigned dh_material = 0;
    bool iris_player_shadow = false;
    bool iris_held_prop = false;
};

inline void bind_held_prop_material( batch &draw, std::string_view item,
                                     const fp3d_iris::material_id_map *entities,
                                     const fp3d_iris::material_id_map *items, bool basic )
{
    draw.shadow_caster = iris_caster::entity;
    draw.iris_player_shadow = true;
    draw.iris_held_prop = true;
    draw.material_class = fp3d_iris::material_class::opaque;
    draw.iris_basic = basic;
    if( entities ) {
        fp3d_iris::virtual_material material;
        material.shader_id = "minecraft:player";
        draw.iris_model_id = entities->resolve( material ).value_or( -1 );
        if( items && !item.empty() ) {
            material.shader_id.clear();
            material.native_id = "cdda:" + std::string( item );
            draw.iris_item_id = items->resolve( material ).value_or( -1 );
        }
    }
}

inline unsigned dh_material_index( const model_key &model, std::string_view id )
{
    const auto contains = [&]( std::string_view name ) {
        return id.find( name ) != id.npos;
    };
    if( model.type == shape::water || contains( "water" ) ) { return 12; }
    if( model.type == shape::plant || contains( "leaves" ) || contains( "t_tree" ) ) { return 1; }
    if( contains( "lava" ) ) { return 6; }
    if( contains( "lamp" ) || contains( "glow" ) ) { return 15; }
    if( contains( "snow" ) ) { return 8; }
    if( contains( "sand" ) ) { return 9; }
    if( contains( "metal" ) || contains( "steel" ) || contains( "railroad" ) ) { return 4; }
    if( contains( "wood" ) || contains( "log" ) || contains( "shingle" ) ) { return 3; }
    if( contains( "grass" ) ) { return 13; }
    if( contains( "dirt" ) || contains( "clay" ) ) { return 5; }
    if( contains( "stone" ) || contains( "rock" ) || contains( "concrete" ) ||
        contains( "brick" ) || contains( "pavement" ) ) { return 2; }
    return 0;
}

inline bool translucent_model( const model_key &model )
{
    return model.type == shape::barrier_pane || model.type == shape::furniture_glass ||
           model.type == shape::kiln_fire || ( model.type == shape::glass_shards && model.clear_glass ) ||
           ( model.type == shape::water && !model.iris_water_material &&
              ( model.horizons || model.native_transparent_water ) );
}

inline bool shore_geometry_visible( model_key::shore_geometry shore, bool iris_water )
{
    using geometry = model_key::shore_geometry;
    return shore == geometry::shared || ( iris_water ?
           shore == geometry::iris_bed || shore == geometry::iris_wall :
           shore == geometry::native_fill || shore == geometry::native_wall );
}

struct reflective_batch {
    batch draws;
    std::array<float, 4> material;
    reflective_surface surface;
    std::vector<std::uint32_t> iris_lights{};
    std::optional<int> iris_water_material{};
};

inline constexpr Uint32 resident_instance_buffer_limit = 16 * 1024 * 1024;

enum class world_lighting_submission { native, pack, discard };

inline world_lighting_submission world_lighting_for_frame(
    std::optional<std::uint64_t> prepared_pack, std::optional<std::uint64_t> available_pack )
{
    if( !prepared_pack ) {
        return world_lighting_submission::native;
    }
    return prepared_pack == available_pack ? world_lighting_submission::pack :
           world_lighting_submission::discard;
}

// Keep each actor separate so the terrain between actors still uses TAA.
constexpr size_t iris_actor_history_limit = fp3d_iris::actor_history_limit;
using iris_actor_rect = std::array<float, 4>;
using iris_actor_rects = std::array<iris_actor_rect, iris_actor_history_limit>;

struct prepared_world {
    struct iris_vehicle_instance {
        tripoint_abs_ms origin;
        float alpha_cutoff;
    };
    fp3d_geometry::mesh geometry;
    std::shared_ptr<const fp3d_geometry::mesh> resident_geometry;
    std::array<float, 3> resident_to_scene{};
    std::optional<fp3d_vrm::vec3> vrm_player_position;
    // Native sprite fallback participates in the same temporal rejection as mesh avatars.
    std::array<float, 4> iris_avatar_sprite_bounds{ 1.f, 1.f, 0.f, 0.f };
    iris_actor_rects iris_actor_bounds{};
    size_t iris_actor_count = 0;
    bool vrm_player_visible = false;
    float vrm_player_opacity = 1.f;
    std::optional<fp3d_upscale::camera_frame> upscale_view;
    std::optional<fp3d_upscale::camera_inputs> upscale_input;
    Uint32 vrm_player_light = 0;
    struct vrm_receiver_column {
        tripoint_abs_ms position;
        bool open_above = false;
        bool open_below = false;
    };
    std::array<vrm_receiver_column, 4> vrm_receivers{};
    std::array<float, 4> vrm_receiver_weights{ 1.f, 0.f, 0.f, 0.f };
    bool vrm_has_receiver_columns = false;
    std::optional<float> vrm_local_light_height;
    int vrm_player_material = -1;
    std::vector<fp3d_gpu::mesh_instance> instances;
    bool has_iris_shore_geometry = false;
    bool has_iris_glass = false;
    bool basic_native_lighting = false;
    std::optional<std::uint64_t> iris_lighting_revision;
    std::vector<fp3d_gpu::mesh_instance> resident_instances;
    std::shared_ptr<const std::vector<fp3d_gpu::mesh_instance>> resident_pages;
    std::shared_ptr<const fp3d_gpu::instance_page_revision> resident_page_revision;
    size_t resident_instance_count = 0;
    // Indexed like the corresponding dynamic and resident GPU instance streams.
    std::array<std::vector<Uint64>, 2> iris_terrain_lights;
    bool iris_gpu_resident_lights = false;
    std::unordered_map<Uint32, iris_vehicle_instance> iris_vehicle_instances;
    std::vector<batch> batches;
    Uint32 sorted_blend_begin = 0;
    std::vector<float> sorted_blend_depths;
    std::vector<batch> priority_actors;
    std::vector<batch> readable_actors;
    std::vector<batch> priority_actor_badges;
    std::optional<batch> unknown_background;
    std::optional<batch> iris_hand;
    std::optional<fp3d_player_model::hand_view> model_hands;
    bool hide_hand = false;
    std::optional<batch> view_item;
    std::vector<reflective_batch> reflective_batches;
    std::vector<batch> shadow_only_batches;
    unsigned material_revision = 0;
    unsigned camera_visible_chunks = 0;
    unsigned model_cache_hits = 0;
    unsigned model_cache_misses = 0;
    unsigned camera_occluded_chunks = 0;
    unsigned camera_occluded_cells = 0;
    unsigned camera_shadow_only_cells = 0;
    unsigned camera_occluded_sprites = 0;
    unsigned camera_shadow_only_sprites = 0;
    unsigned overhead_opaque_roofs = 0;
    unsigned wall_camera_trimmed_instances = 0;
    unsigned static_draw_hits = 0;
    unsigned static_draw_builds = 0;
    unsigned floor_count = 0;
    unsigned wall_count = 0;
    unsigned uncapped_walls = 0;
    unsigned ramp_count = 0;
    unsigned door_count = 0;
    unsigned window_count = 0;
    unsigned plant_count = 0;
    unsigned stair_count = 0;
    unsigned furniture_count = 0;
    fp3d_vehicle::gpu_vehicle_counts vehicle_geometry;
    unsigned sprite_count = 0;
    unsigned missing = 0;
    Uint32 opaque_batches = 0;
    Uint32 badge_end = 0;
    Uint32 blend_end = 0;
    unsigned badge_count = 0;
    unsigned pane_count = 0;
    bool pane_distance_order_reused = false;
    bool pane_depth_order_reused = false;
    unsigned vehicle_pane_count = 0;
    unsigned ground_layer_count = 0;
    unsigned animated_field_count = 0;
    fp3d_gpu_camera_math::matrix4 camera;
    float far_clip = fp3d_camera::far_clip;
    int horizons_distance = 0;
    std::array<float, 4> near_water_bounds{};
    bool horizons_shadows = true;
    struct horizons_draws {
        unsigned batches = 0;
        unsigned instances = 0;
        unsigned triangles = 0;
    } horizons;
    std::array<float, 3> iris_sun{ 0.f, 1.f, 0.f };
    std::array<double, 3> iris_shadow_anchor{};
    fp3d_gpu::directional_light base_light;
    fp3d_gpu::atmosphere_uniforms atmosphere;
    float lightning_flash = 0.f;
    fp3d_projectile_fx::uniforms projectiles;
    Uint32 projectile_count = 0;
    std::array<fp3d_gpu_camera_math::matrix4, 6> point_faces;
    fp3d_gpu_camera_math::matrix4 single_sun_clip_from_world;
    std::optional<fp3d_gpu::sky_uniforms> sky;
    Uint32 width = 512;
    Uint32 height = 512;
    bool overhead = true;
};

inline SDL_FRect hand_sprite_rect( float width, float height, float strike, bool thrust = false )
{
    if( thrust ) {
        const float size = height * ( .52f - .12f * strike );
        return { width * ( .64f - .09f * strike ) - size * .5f,
                 height * ( .72f - .15f * strike ) - size * .5f, size, size };
    }
    const float size = height * .525f * ( 1.f - .22f * strike );
    return { width * ( .81f - .16f * strike ) - size / 2,
             height * ( .86f - .25f * strike ) - size / 2, size, size };
}

inline float hand_sprite_angle( float strike, bool thrust = false )
{
    if( thrust ) {
        return 5.f - 7.f * strike;
    }
    return 20.f + 65.f * strike;
}

inline bool prepare_model_hands( prepared_world &world, const fp3d_player_model::player_renderer &player,
                                const std::optional<fp3d_snapshot::sprite> &item, float strike,
                                bool thrust, bool aiming, bool walking, Uint64 now )
{
    if( world.overhead || world.vrm_player_visible || !world.height ) {
        return false;
    }
    const auto hands = player.first_person_hands( static_cast<float>( world.width ) / world.height,
                       strike, thrust, aiming, walking, now );
    if( !hands ) {
        return false;
    }
    const Uint32 first = static_cast<Uint32>( world.geometry.indices.size() );
    fp3d_gpu::mesh_instance instance;
    if( hands->prop ) {
        player.append_held_mesh( world.geometry, &*hands );
        instance.offset[3] = 1.f;
        // The pack samples albedo even for a vertex-coloured solid.
        if( const auto uv = fp3d_materials::lookup_gpu( fp3d_materials::solid_white_texture ) ) {
            instance.uv_rect = { uv->left, uv->top, uv->right, uv->bottom };
        }
    } else if( item ) {
        // Keep an unmapped item visible at the grip, behind the fingers.
        const auto uv = fp3d_materials::lookup_gpu( fp3d_materials::sprite_key( *item ) );
        if( uv ) {
            instance.uv_rect = { uv->right, uv->top, uv->left, uv->bottom };
            fp3d_geometry::quad_mesh_sink quad( world.geometry );
            quad.normal( 0.f, 0.f, 1.f );
            for( const auto &p : std::array<SDL_FPoint, 4>{ { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } } } ) {
                quad.texcoord( p.x, p.y );
                quad.point( hands->right[0] + .17f * ( p.x - .62f ),
                            hands->right[1] + .17f * ( .78f - p.y ), hands->right[2] - .025f );
            }
        }
    }
    const Uint32 count = static_cast<Uint32>( world.geometry.indices.size() ) - first;
    if( count ) {
        world.view_item = batch{ first, count, static_cast<Uint32>( world.instances.size() ), 1 };
        world.instances.push_back( instance );
    }
    world.model_hands = hands;
    return true;
}

inline void prepare_iris_hand( prepared_world &world, const fp3d_snapshot::sprite &item,
                               const fp3d_camera::pose &pose, float strike, bool thrust = false )
{
    const auto uv = fp3d_materials::lookup_gpu( fp3d_materials::sprite_key( item ) );
    if( !uv ) {
        return;
    }
    const auto rect = hand_sprite_rect( world.width, world.height, strike, thrust );
    const float angle = hand_sprite_angle( strike, thrust ) * .01745329252f;
    const float c = std::cos( angle );
    const float s = std::sin( angle );
    const auto &clip = world.camera.elements;
    const float horizontal = std::hypot( clip[0], clip[1], clip[2] );
    const float vertical = std::hypot( clip[4], clip[5], clip[6] );
    // Place the camera-facing quad just inside the near plane and keep it out
    // of the world batches so that only the pack's hand pass can draw it.
    constexpr float depth = fp3d_camera::near_clip * 1.001f;
    const std::array<float, 3> eye{ pose.eye.x, pose.eye.height, pose.eye.y };
    world.iris_hand = batch{ static_cast<Uint32>( world.geometry.indices.size() ), 6,
                            static_cast<Uint32>( world.instances.size() ), 1 };
    fp3d_gpu::mesh_instance instance;
    instance.uv_rect = { uv->right, uv->top, uv->left, uv->bottom };
    world.instances.push_back( instance );
    fp3d_geometry::quad_mesh_sink quad( world.geometry );
    quad.normal( -clip[12], -clip[13], -clip[14] );
    for( const auto &corner : std::array<SDL_FPoint, 4>{ { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } } } ) {
        const float x = ( corner.x - .5f ) * rect.w;
        const float y = ( corner.y - .5f ) * rect.h;
        const float sx = rect.x + rect.w / 2 + c * x - s * y;
        const float sy = rect.y + rect.h / 2 + s * x + c * y;
        const float right = ( 2 * sx / world.width - 1 ) * depth / horizontal;
        const float up = ( 1 - 2 * sy / world.height ) * depth / vertical;
        std::array<float, 3> position;
        for( size_t axis = 0; axis < position.size(); ++axis ) {
            position[axis] = eye[axis] + clip[12 + axis] * depth +
                             clip[axis] / horizontal * right + clip[4 + axis] / vertical * up;
        }
        quad.texcoord( corner.x, corner.y );
        quad.point( position[0], position[1], position[2] );
    }
}

// These cells need only a floor or wall and its supporting slab.
inline bool can_cache_terrain( const fp3d_snapshot::cell &tile, bool water_surface,
                               std::unordered_map<std::string_view, bool> &types, bool allow_furniture = false )
{
    if( ( tile.kind != kind::floor && tile.kind != kind::wall ) ||
        ( tile.kind == kind::floor && !tile.floor_present ) || tile.open_air ||
        tile.goes_up || tile.goes_down || tile.is_ramp || tile.exterior_only ||
        tile.ceiling_present || tile.cutaway_ceiling || tile.glass_ceiling ||
        tile.open_structure_above || tile.metal_deck_railing || ( tile.furniture && !allow_furniture ) ||
        !tile.ground_fields.empty() || !tile.vegetation.empty() || water_surface ) {
        return false;
    }
    const auto [entry, inserted] = types.try_emplace( tile.terrain, false );
    if( inserted ) {
        const std::string &id = tile.terrain;
        entry->second = !id.empty() && !fp3d_furniture::world_prop( id ) && !fp3d_pit::open( id ) &&
                        id != "t_radio_tower" && id != "t_wood_stairs_up_half" &&
                        id != "t_metal_floor_no_roof" && id != "t_floor_metal_gangway" &&
                        id.compare( 0, 11, "t_guardrail" ) != 0 && id.compare( 0, 9, "t_treetop" ) != 0 &&
                        id.find( "door" ) == std::string::npos &&
                        !fp3d_snapshot::broken_glass_wall( id ) && !fp3d_scene::closed_glass_shutter( id ) &&
                        !fp3d_snapshot::is_glass_roof( id ) && !fp3d_snapshot::is_chain_gate( id ) &&
                        !fp3d_snapshot::is_metal_gate( id ) &&
                        !fp3d_snapshot::is_picket_gate( id ) &&
                        id != "t_column" && id != "t_pillar" && id != "t_little_column" &&
                        id != "t_column_halfway";
    }
    return entry->second;
}

inline bool photon_coverage_tile( const fp3d_snapshot::cell &tile )
{
    // Inert opaque Photon material IDs only. Keep vegetation, glass and
    // user-authored terrain out of this bounded camera proof.
    return tile.terrain == "t_wall" || tile.terrain == "t_floor" ||
           tile.terrain == "t_pavement" || tile.terrain == "t_concrete_floor" ||
           tile.terrain == "t_dirt" || tile.terrain == "t_sidewalk";
}

inline bool can_supply_wall_floor( const fp3d_snapshot::cell &tile, bool covered )
{
    return tile.kind == kind::floor && tile.floor_present && !tile.open_air &&
           !tile.is_ramp && !tile.goes_up && !tile.goes_down && !tile.exterior_only &&
           covered == ( tile.ceiling_present || tile.glass_ceiling || tile.cutaway_ceiling ) &&
           !fp3d_furniture::world_prop( tile.terrain ) &&
           !fp3d_pit::open( tile.terrain ) &&
           !fp3d_snapshot::is_glass_roof( tile.terrain ) &&
           fp3d_scene::water_surface_offset( tile ) == 0.f;
}

inline std::string wall_floor_material_key( const fp3d_snapshot::cell &tile )
{
    return !tile.vegetation.empty() && tile.vegetation == tile.terrain &&
           tile.terrain.compare( 0, 7, "t_grass" ) != 0 ? "t_dirt" :
           fp3d_materials::terrain_key( tile );
}

class terrain_recipes
{
    public:
        struct recipe {
            std::optional<fp3d_materials::uv_rect> uv;
            reflective_surface surface = reflective_surface::none;
            bool opaque = true;
        };

        const recipe &get( std::size_t slot, const fp3d_snapshot::cell &tile,
                           unsigned atlas_revision, std::size_t atlas_slots ) {
            const auto version = std::make_pair( atlas_revision, atlas_slots );
            if( atlas_layout_ != version ) {
                for( auto &item : entries_ ) {
                    item.valid = false;
                }
                atlas_layout_ = version;
            }
            auto &item = entries_[slot];
            if( !item.valid || item.terrain != tile.terrain ||
                item.ground_connections != tile.ground_connections ||
                item.roof_connections != tile.roof_connections ||
                item.wood_wall_tile != tile.wood_wall_tile ) {
                item.terrain = tile.terrain;
                item.ground_connections = tile.ground_connections;
                item.roof_connections = tile.roof_connections;
                item.wood_wall_tile = tile.wood_wall_tile;
                item.value.uv = fp3d_materials::lookup_gpu( fp3d_materials::terrain_key( tile ) );
                item.value.opaque = !item.value.uv || fp3d_materials::gpu_rect_is_opaque( *item.value.uv );
                const auto pavement = fp3d_scene::classify_pavement( tile.terrain );
                item.value.surface = pavement == fp3d_scene::pavement_surface::concrete ?
                                     reflective_surface::concrete :
                                     pavement == fp3d_scene::pavement_surface::asphalt ?
                                     reflective_surface::asphalt : reflective_surface::none;
                item.valid = true;
            }
            return item.value;
        }

    private:
        struct entry {
            recipe value;
            std::string terrain;
            int ground_connections = -1;
            int roof_connections = -1;
            std::pair<int, int> wood_wall_tile{ -1, 0 };
            bool valid = false;
        };
        std::array<entry, 64> entries_;
        std::pair<unsigned, std::size_t> atlas_layout_{};
};

// Retain spatial data while the snapshot reuses its geometry. Chunks admit both camera
// and shadow candidates; individual cells still use the exact frustum test.
class terrain_index
{
    public:
        struct wall_floor_art {
            std::string_view material;
            std::optional<fp3d_materials::uv_rect> uv;
            bool opaque = false;
        };

        explicit terrain_index( bool retain_recipes = true, bool resident = false,
                                bool split_terrain_instances = false, bool coarse_iris_pages = false,
                                bool stable_iris_ranges = false, bool cache_static_draws = true,
                                bool cache_pane_sort = true, bool early_camera_culling = true,
                                bool reduce_wall_faces = true ) :
            retain_models_on_gpu( resident ), split_terrain_instances( split_terrain_instances ),
            coarse_iris_pages( coarse_iris_pages && !split_terrain_instances ),
            stable_iris_ranges( stable_iris_ranges && !split_terrain_instances && !this->coarse_iris_pages ),
            resident_pages( split_terrain_instances || this->coarse_iris_pages || this->stable_iris_ranges,
                            this->stable_iris_ranges ? instance_pages::layout::batch_ranges :
                            this->coarse_iris_pages ? instance_pages::layout::block_16 :
                            instance_pages::layout::block_8 ), cache_pane_sorting( cache_pane_sort ), early_camera_culling( early_camera_culling ),
            reduce_wall_faces( reduce_wall_faces ), retain_recipes_( retain_recipes ),
            cache_static_draws_( cache_static_draws ) {}

        using shore_cache = fp3d_shore_cache<tripoint_abs_ms>;
        struct static_draw_page;
        struct chunk {
            tripoint_abs_ms anchor;
            float radius;
            shore_cache::mask shore;
            terrain_recipes *recipes = nullptr;
            static_draw_page *static_draws = nullptr;
            bool static_lookup_ready = false;
            shore_cache::mask occupied = 0;
            bool duplicate_cells = false;
            bool occlusion_bounded = true;
            bool photon_occlusion_bounded = true;
        };
        using chunk_span = fp3d_terrain_worker::span;

        void stage_background( const fp3d_snapshot::scene_snapshot &scene ) {
            const fp3d_terrain_worker::key id{ scene.geometry_generation, scene.cells.size() };
            constexpr std::size_t min_cells = 2048;
            if( matching_layout( scene ) || !id.first || id.first == geometry_generation_ ||
                id.second < min_cells || id.second > fp3d_terrain_worker::max_cells ) {
                cancel_background();
                return;
            }
            if( staged_geometry_ == id ) {
                return;
            }
            cancel_background();
            try {
                if( !background_ ) {
                    background_ = std::make_unique<fp3d_terrain_worker>();
                }
                std::vector<tripoint_abs_ms> positions;
                std::vector<fp3d_terrain_worker::cell_hint> hints;
                std::unordered_map<std::string_view, bool> types;
                positions.reserve( id.second );
                hints.reserve( id.second );
                for( const auto &tile : scene.cells ) {
                    // Terrain definitions (including modded glass roofs) belong
                    // to the main thread. No string views escape this loop.
                    positions.push_back( tile.position );
                    const bool water = fp3d_scene::water_surface_offset( tile ) < 0.f;
                    const bool plain = retain_recipes_ && can_cache_terrain( tile, water, types );
                    hints.push_back( { tile.vegetation_height, water, tile.exterior_only,
                                       plain, plain && photon_coverage_tile( tile ) } );
                }
                auto shared = std::make_shared<const decltype( hints )>( std::move( hints ) );
                if( background_->submit( id, std::move( positions ), shared ) ) {
                    staged_geometry_ = id;
                    staged_hints_ = std::move( shared );
                }
            } catch( ... ) {
                // A failed submission just leaves the existing synchronous path in place.
            }
        }

        bool background_ready() {
            return staged_geometry_ && background_ && background_->has_result( *staged_geometry_ );
        }

        void cancel_background() {
            if( staged_geometry_ ) {
                staged_geometry_.reset();
                staged_hints_.reset();
                if( background_ ) {
                    background_->cancel();
                }
            }
        }

        struct opening_orientation {
            std::optional<std::array<bool, 4>> fence;
            std::optional<std::array<bool, 4>> prison;
            std::optional<std::array<bool, 4>> glass;
            std::optional<unsigned> prop_turn;
            std::optional<bool> turned;
            std::optional<float> door_swing;
            std::optional<int> door_partner_side;
            std::optional<float> gate_swing;
            std::optional<const fp3d_snapshot::cell *> window_wall;
        };

        opening_orientation &orientation_at( size_t ordinal, opening_orientation &fallback ) {
            if( const auto it = orientations_.find( ordinal ); it != orientations_.end() ) {
                return it->second;
            }
            constexpr size_t max_entries = 16 * 1024;
            return orientations_.size() < max_entries ?
                   orientations_.try_emplace( ordinal ).first->second : fallback;
        }

        size_t orientation_entries() const {
            return orientations_.size();
        }

        void invalidate_vehicle_roofs() {
            roofs_current_ = false;
        }

        void prepare_wall_floors( unsigned revision, size_t slots, bool atlas_available ) {
            const auto layout = std::make_tuple( revision, slots, atlas_available );
            if( wall_floor_layout_ != layout ) {
                wall_floor_cells.clear();
                wall_floor_materials_.clear();
                wall_floor_layout_ = layout;
            }
        }

        const wall_floor_art *wall_floor_for_material( std::string material ) {
            if( const auto it = wall_floor_materials_.find( material ); it != wall_floor_materials_.end() ) {
                return &it->second;
            }
            const auto uv = fp3d_materials::lookup_gpu( material );
            const bool opaque = uv && fp3d_materials::gpu_rect_is_opaque( *uv );
            if( !opaque && material != "t_dirt" ) {
                return nullptr;
            }
            const auto it = wall_floor_materials_.try_emplace( std::move( material ) ).first;
            it->second = { it->first, uv, opaque };
            return &it->second;
        }

        bool ensure( const fp3d_snapshot::scene_snapshot &scene, bool landscape ) {
            bool used_background = false;
            if( !scene.geometry_generation || geometry_generation_ != scene.geometry_generation ||
                allocation_ != scene.cells.data() || cell_count_ != scene.cells.size() ||
                landscape_ != landscape ) {
                if( landscape_ == landscape && matching_layout( scene ) ) {
                    refresh_layout_contents( scene, landscape );
                } else {
                    draw_inputs.clear();
                    used_background = rebuild( scene, landscape );
                }
                roofs_current_ = false;
            }
            if( !roofs_current_ ) {
                // Vehicle silhouettes may change without changing terrain.
                vehicle_roofs = landscape && !scene.vehicles.empty() ?
                                fp3d_scene::find_vehicle_roof_ghosts( scene,
                [&]( const tripoint_abs_ms &position ) { return cells.get( position ); } ) :
                                fp3d_scene::vehicle_roof_visibility{};
                roofs_current_ = true;
            }
            return used_background;
        }

        using instance_group = std::vector<fp3d_gpu::mesh_instance>;
        using instance_group_map = std::map<model_key, instance_group>;

        // Compact draw lists follow the existing spatial spans and preserve snapshot
        // order within each model. Model IDs already include the native/Iris pass.
        struct static_draw_record {
            fp3d_gpu::mesh_instance instance;
            // Both variants share the instance. Only exposed pavement
            // needs two different model keys when rain starts or stops.
            std::uint32_t dry_model;
            std::uint32_t wet_model;
        };
        struct static_draw_cell {
            size_t first = 0;
            unsigned char count = 0;
            unsigned char floors = 0;
            unsigned char walls = 0;
            unsigned char uncapped = 0;
            unsigned char furniture = 0;
            unsigned char missing = 0;
            enum state : unsigned char { unbuilt, cached, dynamic } status = unbuilt;
        };
        struct static_draw_page {
            std::array<static_draw_cell, 64> slots{};
            std::vector<static_draw_record> records;
            // Owned, exact inputs, including across page edges. Snapshot cells
            // can be moved or mutated before the next render preparation.
            static constexpr int side = shore_cache::width + 2;
            using layer = std::array<std::optional<fp3d_snapshot::cell>, side * side>;
            std::array<std::unique_ptr<layer>, 2> inputs;
            uint64_t generation = 0;
            shore_cache::mask shore = 0;
        };

        // A page describes a physical storey, not a view. Cut surfaces use
        // the live path. Camera tint and Iris visibility are applied on replay.
        using static_draw_layout = std::tuple<unsigned, size_t, std::uint64_t, std::uint64_t, int,
              bool, bool, bool, bool>;
        bool begin_static_draws( const static_draw_layout &layout ) {
            constexpr size_t max_cells = 128 * 1024;
            if( !cache_static_draws_ || !retain_recipes_ || !geometry_generation_ ||
                !landscape_ || cell_count_ > max_cells ) {
                return false;
            }
            constexpr size_t max_models = 2048;
            if( !static_draw_layout_ || *static_draw_layout_ != layout ||
                static_draw_models.size() > max_models ) {
                clear_static_draws();
                static_draw_layout_ = layout;
            }
            if( draw_inputs.empty() ) {
                draw_inputs.resize( cell_count_ );
                for( size_t i = 0; i < cell_count_; ++i ) {
                    const auto &tile = allocation_[i];
                    auto &input = draw_inputs[i];
                    input.position = tile.position;
                    input.vegetation_height = tile.vegetation_height;
                    input.wall = tile.kind == fp3d_snapshot::terrain_kind::wall;
                    input.furniture = bool( tile.furniture );
                    input.plain = plain_cells[i];
                    input.remembered = tile.known == fp3d_snapshot::knowledge::remembered;
                    if( tile.over_avatar_region && !tile.open_structure_above ) {
                        // A lifted slab changes the cap or wetness of the
                        // tile below even if only the upper tile is marked.
                        input.touches_cut = true;
                        if( const auto *below = cells.get( tile.position + tripoint_rel_ms::below ) ) {
                            draw_inputs[below - allocation_].touches_cut = true;
                        }
                    }
                }
            }
            static_draw_bindings.assign( static_draw_models.size(), nullptr );
            return true;
        }
        void clear_static_draws() {
            static_draw_layout_.reset();
            static_draw_pages_.clear();
            for( auto &bucket : chunks ) {
                bucket.static_draws = nullptr;
                bucket.static_lookup_ready = false;
            }
            static_draw_models.clear();
            dimmed_models_.clear();
            static_draw_keys_.clear();
            static_draw_bindings.clear();
        }
        std::uint32_t static_draw_model( const model_key &key ) {
            // The cache is limited to 2048 keys at frame start and at
            // most 128K cells can contribute new static draws in this frame.
            const auto [it, inserted] = static_draw_keys_.try_emplace( key,
                                        static_cast<std::uint32_t>( static_draw_models.size() ) );
            if( inserted ) {
                static_draw_models.push_back( &it->first );
                static_draw_bindings.push_back( nullptr );
            }
            return it->second;
        }
        std::uint32_t dimmed_model( std::uint32_t id ) {
            if( !static_draw_models[id]->iris_terrain_material ) {
                return id;
            }
            if( id >= dimmed_models_.size() ) {
                dimmed_models_.resize( static_draw_models.size(), 0 );
            }
            if( !dimmed_models_[id] ) {
                auto key = *static_draw_models[id];
                key.iris_overhead_occluded = true;
                dimmed_models_[id] = static_draw_model( key ) + 1;
            }
            return dimmed_models_[id] - 1;
        }
        static_draw_record static_draw( const fp3d_gpu::mesh_instance &instance, const model_key &model,
                                        reflective_surface wet_surface ) {
            const auto id = static_draw_model( model );
            if( model.type != shape::floor || wet_surface == reflective_surface::none ) {
                return { instance, id, id };
            }
            auto other = model;
            if( model.surface == reflective_surface::none ) {
                other.surface = wet_surface;
                return { instance, id, static_draw_model( other ) };
            }
            other.surface = reflective_surface::none;
            return { instance, static_draw_model( other ), id };
        }
        static_draw_page *draw_page( chunk &bucket ) {
            if( bucket.static_lookup_ready ) {
                return bucket.static_draws;
            }
            bucket.static_lookup_ready = true;
            if( bucket.duplicate_cells ) {
                return nullptr;
            }
            constexpr size_t max_pages = 768;
            auto found = static_draw_pages_.find( bucket.anchor );
            if( found == static_draw_pages_.end() && static_draw_pages_.size() == max_pages ) {
                return nullptr;
            }
            auto &page = found != static_draw_pages_.end() ? found->second :
                         static_draw_pages_.try_emplace( bucket.anchor ).first->second;
            if( page.generation != chunk_generation_ ) {
                refresh_static_page( page, bucket );
                page.generation = chunk_generation_;
            }
            bucket.static_draws = &page;
            return bucket.static_draws;
        }

        std::vector<const model_key *> static_draw_models;
        std::vector<instance_group *> static_draw_bindings;

        // Keep group allocations across neighbouring camera/position updates.
        // Contents and visibility are still rebuilt, and map order is unchanged.
        instance_group_map &begin_model_groups() {
            constexpr std::size_t max_groups = 2048;
            constexpr std::size_t max_bytes = 32 * 1024 * 1024;
            std::size_t bytes = 0;
            if( model_groups_.size() > max_groups ) {
                model_groups_.clear();
            }
            for( auto it = model_groups_.begin(); it != model_groups_.end(); ) {
                auto &group = it->second;
                if( group.empty() || group.capacity() > ( max_bytes - bytes ) / sizeof( instance_group::value_type ) ) {
                    it = model_groups_.erase( it );
                } else {
                    bytes += group.capacity() * sizeof( instance_group::value_type );
                    group.clear();
                    ++it;
                }
            }
            return model_groups_;
        }

        fp3d_cell_index cells;
        const bool retain_models_on_gpu;
        const bool split_terrain_instances;
        const bool coarse_iris_pages;
        const bool stable_iris_ranges;
        static constexpr size_t split_page_budget = 96;
        fp3d_geometry::model_mesh_cache<model_key> model_meshes;
        fp3d_geometry::resident_model_meshes<model_key> resident_models;
        using page_key = std::pair<std::optional<tripoint_abs_ms>, model_key>;
        using instance_pages = fp3d_gpu::instance_pages<page_key, fp3d_gpu::mesh_instance>;
        instance_pages resident_pages;
        const bool cache_pane_sorting;
        const bool early_camera_culling;
        const bool reduce_wall_faces;
        fp3d_gpu::pane_order pane_distances;
        fp3d_gpu::pane_order pane_depths;
        fp3d_vehicle::gpu_body_visibility body_visibility;

        void begin_resident_pages( unsigned revision ) {
            if( page_revision_ != revision ) {
                resident_pages.clear();
                page_revision_ = revision;
            }
            resident_pages.begin_frame();
        }
        shore_cache shore;
        fp3d_scene::vehicle_roof_visibility vehicle_roofs;
        std::vector<chunk> chunks;
        std::vector<chunk_span> chunk_spans;
        std::vector<bool> plain_cells;
        // Only these inputs are needed on a draw-list hit. Keep them contiguous
        // so frustum and exception checks don't touch the much larger cells.
        struct draw_input {
            tripoint_abs_ms position;
            float vegetation_height;
            bool wall;
            bool furniture;
            bool plain;
            bool remembered;
            bool touches_cut = false;
        };
        std::vector<draw_input> draw_inputs;
        // A floor entry supplies artwork to neighbouring walls. A wall entry
        // caches its floor choice when the camera can see all four neighbours.
        std::vector<const wall_floor_art *> wall_floor_cells;
        static constexpr int chunk_width = shore_cache::width;
        static constexpr float chunk_half_width = ( chunk_width - 1 ) * .5f;

    private:
        void refresh_static_page( static_draw_page &page, const chunk &bucket ) const {
            // A shore bit selects the slab depth at that exact slot. The
            // neighbouring water change is also covered by the halo below.
            std::bitset<chunk_width * chunk_width> dirty( page.shore ^ bucket.shore );
            page.shore = bucket.shore;
            if( !page.inputs[0] ) {
                dirty.set();
            }
            // Both storeys include the one-cell halo. Walls consult adjacent
            // supports and their caps, furniture links across page boundaries.
            for( int z = 0; z <= 1; ++z ) {
                auto &layer = page.inputs[z];
                // An old upper layer must still be compared once when the
                // last roof disappears, even if it was outside this page.
                if( !layer && bucket.anchor.z() + z > highest_chunk_z_ ) {
                    continue;
                }
                bool populated = false;
                for( int y = -1; y <= chunk_width; ++y ) {
                    for( int x = -1; x <= chunk_width; ++x ) {
                        const auto *tile = cells.get( bucket.anchor + tripoint_rel_ms( x, y, z ) );
                        if( !layer ) {
                            if( !tile ) {
                                continue;
                            }
                            layer = std::make_unique<static_draw_page::layer>();
                        }
                        populated |= tile != nullptr;
                        auto &old = ( *layer )[( y + 1 ) * static_draw_page::side + x + 1];
                        if( same_static_input( old, tile ) ) {
                            continue;
                        }
                        if( tile ) {
                            old = *tile;
                        } else {
                            old.reset();
                        }
                        if( dirty.all() ) {
                            continue;
                        }
                        const int bottom = std::min( chunk_width - 1, y + 1 );
                        const int right = std::min( chunk_width - 1, x + 1 );
                        for( int row = std::max( 0, y - 1 ); row <= bottom; ++row ) {
                            for( int col = std::max( 0, x - 1 ); col <= right; ++col ) {
                                dirty.set( row * chunk_width + col );
                            }
                        }
                    }
                }
                if( !populated ) {
                    layer.reset();
                }
            }
            if( dirty.none() ) {
                return;
            }
            if( dirty.all() ) {
                page.slots.fill( {} );
                page.records.clear();
                return;
            }
            // Records are appended in camera traversal order, independent of
            // slot order. Compact in source order so no live range is overwritten.
            std::array<static_draw_cell *, chunk_width * chunk_width> live;
            size_t count = 0;
            bool reclaim = false;
            for( size_t i = 0; i < page.slots.size(); ++i ) {
                auto &slot = page.slots[i];
                if( dirty.test( i ) ) {
                    reclaim |= slot.count != 0;
                    slot = {};
                } else if( slot.count ) {
                    live[count++] = &slot;
                }
            }
            if( !reclaim ) {
                return;
            }
            std::sort( live.begin(), live.begin() + count, []( const auto *a, const auto *b ) {
                return a->first < b->first;
            } );
            size_t write = 0;
            for( size_t i = 0; i < count; ++i ) {
                auto &slot = *live[i];
                if( write != slot.first ) {
                    for( size_t j = 0; j < slot.count; ++j ) {
                        page.records[write + j] = std::move( page.records[slot.first + j] );
                    }
                    slot.first = write;
                }
                write += slot.count;
            }
            page.records.resize( write );
        }

        // A dry land floor has no knowledge-dependent neighbours. Its tint,
        // wet sheen and Iris group come from the current camera at draw time.
        // Wall joins, water caps and furniture still use exact mask inputs.
        static bool floor_appearance_only( const fp3d_snapshot::cell &tile ) {
            return tile.kind == fp3d_snapshot::terrain_kind::floor && !tile.water &&
                   !tile.furniture && fp3d_scene::water_surface_offset( tile ) == 0.f;
        }

        static bool same_static_input( const std::optional<fp3d_snapshot::cell> &old,
                                       const fp3d_snapshot::cell *next ) {
            if( !old || !next ) {
                return bool( old ) == ( next != nullptr );
            }
            const auto &a = *old;
            const auto &b = *next;
            const auto attributes = []( const fp3d_snapshot::cell &c ) {
                return std::tie( c.terrain, c.roof_connections, c.ground_connections, c.wood_wall_tile,
                                 c.kind, c.vegetation, c.vegetation_height, c.pane,
                                 c.exterior_only, c.ceiling_present, c.cutaway_ceiling, c.glass_ceiling,
                                 c.ceiling_surface, c.floor_present, c.metal_deck_railing,
                                 c.open_structure_above, c.open_air, c.goes_up, c.goes_down, c.is_ramp,
                                 c.ramp_delta, c.over_avatar_region, c.furniture_turns );
            };
            // Start and end of the static path care whether ground fields
            // exist; their actual contents are drawn by the uncached path.
            return attributes( a ) == attributes( b ) &&
                   ( a.known == b.known || floor_appearance_only( b ) ) &&
                   a.ground_fields.empty() == b.ground_fields.empty() &&
                   a.water == b.water && bool( a.furniture ) == bool( b.furniture ) &&
                   ( !a.furniture || ( a.furniture->id == b.furniture->id &&
                                       a.furniture->shape == b.furniture->shape ) );
        }

        struct chunk_record {
            uint64_t generation = 0;
            size_t index = 0;
            std::unique_ptr<terrain_recipes> recipes;
        };

        bool matching_layout( const fp3d_snapshot::scene_snapshot &scene ) const {
            static const bool qa_eager =
                std::getenv( "CDDA_FP3D_QA_LEGACY_TERRAIN_LAYOUT" ) != nullptr;
            return !qa_eager && scene.terrain_layout_generation &&
                   scene.terrain_layout_generation == terrain_layout_generation_ &&
                   scene.cells.size() == cell_count_;
        }

        void invalidate_readers( const tripoint_abs_ms &lo, const tripoint_abs_ms &hi ) {
            for( int z = lo.z() - 1; z <= lo.z(); ++z ) {
                for( int y = lo.y(); y <= hi.y(); ++y ) {
                    for( int x = lo.x(); x <= hi.x(); ++x ) {
                        const tripoint_abs_ms anchor( x * chunk_width, y * chunk_width, z );
                        const auto it = static_draw_pages_.find( anchor );
                        if( it != static_draw_pages_.end() ) {
                            it->second.generation = 0;
                        }
                    }
                }
            }
        }

        void invalidate_window( const fp3d_snapshot::scene_snapshot &scene ) {
            // Ground connectivity can change one cell beyond a physical edit.
            // Each page then reads one more cell, on its own layer and above.
            // Adjacent entries in an entering strip usually have the same readers.
            std::optional<std::pair<tripoint_abs_ms, tripoint_abs_ms>> last;
            const auto mark = [&]( const tripoint_abs_ms &p, int radius ) {
                const auto lo = shore_cache::block_of( p + tripoint_rel_ms( -radius, -radius, 0 ) );
                const auto hi = shore_cache::block_of( p + tripoint_rel_ms( radius, radius, 0 ) );
                if( !last || last->first != lo || last->second != hi ) {
                    invalidate_readers( lo, hi );
                    last.emplace( lo, hi );
                }
            };
            for( const auto &p : scene.terrain_changes ) {
                mark( p, 2 );
            }
            for( const size_t i : scene.terrain_mask_changes ) {
                if( !floor_appearance_only( scene.cells[i] ) ) {
                    mark( scene.cells[i].position, 1 );
                }
            }
        }

        void refresh_layout_contents( const fp3d_snapshot::scene_snapshot &scene, bool landscape ) {
            const bool mask_only = scene.visibility_base &&
                                   scene.visibility_base == geometry_generation_ &&
                                   !scene.visibility_changes.empty();
            if( !mask_only ) {
                draw_inputs.clear();
                wall_floor_cells.clear();
            } else if( !draw_inputs.empty() ) {
                for( const size_t i : scene.visibility_changes ) {
                    draw_inputs[i].remembered = scene.cells[i].known == fp3d_snapshot::knowledge::remembered;
                }
            }
            // Openings depend on physical neighbours. Window surrounds
            // additionally hold a pointer into the current cell vector.
            if( !mask_only || allocation_ != scene.cells.data() ) {
                orientations_.clear();
            }
            geometry_generation_ = scene.geometry_generation;
            allocation_ = scene.cells.data();
            cells.bind( scene.cells );
            cancel_background();
            if( !landscape || !scene.geometry_generation ) {
                clear_static_draws();
            }
            if( mask_only ) {
                // A static page samples its own floor and the floor above,
                // including a one-cell border. Invalidate every such reader,
                // even a page that is currently outside the frustum. Keep
                // already-stale pages stale until their next actual draw.
                if( !static_draw_pages_.empty() ) {
                    size_t affected = 0;
                    for( const size_t i : scene.visibility_changes ) {
                        if( floor_appearance_only( scene.cells[i] ) ) {
                            continue;
                        }
                        if( ++affected > scene.cells.size() / 12 ) {
                            ++chunk_generation_;
                            break;
                        }
                        const auto &p = scene.cells[i].position;
                        const auto lo = shore_cache::block_of( p + tripoint_rel_ms( -1, -1, 0 ) );
                        const auto hi = shore_cache::block_of( p + tripoint_rel_ms( 1, 1, 0 ) );
                        invalidate_readers( lo, hi );
                    }
                }
            } else {
                ++chunk_generation_;
            }
            // A retained physical layout also proves stable plain/opaque
            // classification; neither predicate reads the visibility mask.
            // Revalidating owned page inputs still sees new visibility.
            for( auto &bucket : chunks ) {
                bucket.static_draws = nullptr;
                bucket.static_lookup_ready = false;
            }
            fp3d_regression::stage_sample( "gpu_terrain_layout_reused", 0 );
        }

        bool rebuild( const fp3d_snapshot::scene_snapshot &scene, bool landscape ) {
            const bool sliding = landscape && landscape_ && scene.terrain_delta_base &&
                                 scene.terrain_delta_base == geometry_generation_ &&
                                 scene.geometry_generation && !static_draw_pages_.empty();
            const auto prior = chunk_generation_;
            if( sliding ) {
                invalidate_window( scene );
            }
            geometry_generation_ = scene.geometry_generation;
            terrain_layout_generation_ = scene.terrain_layout_generation;
            allocation_ = scene.cells.data();
            cell_count_ = scene.cells.size();
            landscape_ = landscape;
            const fp3d_terrain_worker::key id{ scene.geometry_generation, scene.cells.size() };
            // If only the index (or neither result) is ready, reuse the
            // immutable classifications from this exact geometry revision.
            const auto hints = staged_geometry_ == id ? std::move( staged_hints_ ) : nullptr;
            auto prepared = hints && background_ ? background_->take_prepared( id ) : std::nullopt;
            // Stop obsolete work before the synchronous fallback needs the CPU.
            cancel_background();
            if( prepared ) {
                cells = std::move( prepared->cells );
                cells.bind( scene.cells );
            } else {
                cells.rebuild( scene.cells );
            }
            chunks.clear();
            chunk_spans.clear();
            plain_cells.clear();
            wall_floor_cells.clear();
            // Includes cells on both sides of chunk boundaries. A new
            // geometry revision or allocation invalidates every pointer.
            orientations_.clear();
            if( !landscape || !scene.geometry_generation ) {
                clear_static_draws();
            }
            shore_cache::blocks water;
            if( landscape && retain_recipes_ && !( prepared && prepared->plan ) ) {
                plain_cells.reserve( scene.cells.size() );
            }
            std::unordered_map<std::string_view, bool> types;
            const auto generation = ++chunk_generation_;
            if( prepared && prepared->plan ) {
                auto &plan = *prepared->plan;
                shore = std::move( plan.shore );
                if( landscape ) {
                    chunks.reserve( plan.pages.size() );
                    chunk_spans = std::move( plan.spans );
                    if( retain_recipes_ ) {
                        plain_cells = std::move( plan.plain_cells );
                    }
                    for( const auto &page : plan.pages ) {
                        auto &record = chunk_records_[page.key];
                        record.generation = generation;
                        record.index = chunks.size();
                        const tripoint_abs_ms anchor( page.key.x() * chunk_width, page.key.y() * chunk_width,
                                                      page.key.z() );
                        chunks.push_back( { anchor, page.radius, 0 } );
                        auto &bucket = chunks.back();
                        if( !retain_recipes_ ) {
                            continue;
                        }
                        if( cache_static_draws_ ) {
                            bucket.occupied = page.occupied;
                            bucket.duplicate_cells = page.duplicates;
                        }
                        bucket.occlusion_bounded = page.all_plain;
                        bucket.photon_occlusion_bounded = page.all_photon;
                        if( page.any_plain ) {
                            if( !record.recipes ) {
                                record.recipes = std::make_unique<terrain_recipes>();
                            }
                            bucket.recipes = record.recipes.get();
                        }
                    }
                }
            } else {
                chunk_record *current = nullptr;
                tripoint_abs_ms current_key;
                // The farthest cell center is under five metres from the chunk center.
                constexpr float margin = fp3d_terrain_worker::page_margin;
                constexpr float minimum_radius = fp3d_terrain_worker::minimum_cell_radius;
                for( size_t i = 0; i < scene.cells.size(); ++i ) {
                    const auto &tile = scene.cells[i];
                    const auto *hint = hints ? &( *hints )[i] : nullptr;
                    const bool water_surface = hint ? hint->water_surface :
                                               fp3d_scene::water_surface_offset( tile ) < 0.f;
                    if( water_surface && !tile.exterior_only && cells.get( tile.position ) == &tile ) {
                        water[shore_cache::block_of( tile.position )] |= shore_cache::cell_bit( tile.position );
                    }
                    if( !landscape ) {
                        continue;
                    }
                    const auto key = shore_cache::block_of( tile.position );
                    // Map captures run across several cells of the same chunk in a row.
                    if( !current || current_key != key ) {
                        current = &chunk_records_[key];
                        current_key = key;
                        if( current->generation != generation ) {
                            current->generation = generation;
                            current->index = chunks.size();
                            const tripoint_abs_ms anchor( key.x() * chunk_width, key.y() * chunk_width, key.z() );
                            chunks.push_back( { anchor, margin + minimum_radius, 0 } );
                        }
                        if( !chunk_spans.empty() ) {
                            chunk_spans.back().end = i;
                        }
                        chunk_spans.push_back( { i, 0, current->index } );
                    }
                    auto &bucket = chunks[current->index];
                    if( cache_static_draws_ && retain_recipes_ ) {
                        const auto bit = shore_cache::cell_bit( tile.position );
                        bucket.duplicate_cells |= ( bucket.occupied & bit ) != 0;
                        bucket.occupied |= bit;
                    }
                    if( tile.vegetation_height > minimum_radius - .5f ) {
                        bucket.radius = std::max( bucket.radius, margin + ( tile.vegetation_height + .5f ) );
                    }
                    if( !retain_recipes_ ) {
                        continue;
                    }
                    const bool plain = hint ? hint->plain : can_cache_terrain( tile, water_surface, types );
                    plain_cells.push_back( plain );
                    bucket.occlusion_bounded &= plain;
                    bucket.photon_occlusion_bounded &= plain && ( hint ? hint->photon : photon_coverage_tile( tile ) );
                    if( plain && !bucket.recipes ) {
                        if( !current->recipes ) {
                            current->recipes = std::make_unique<terrain_recipes>();
                        }
                        bucket.recipes = current->recipes.get();
                    }
                }
                shore.update( std::move( water ) );
            }
            if( !landscape ) {
                return prepared.has_value();
            }
            if( !chunk_spans.empty() ) {
                chunk_spans.back().end = scene.cells.size();
            }
            highest_chunk_z_ = std::numeric_limits<int>::min();
            for( auto it = chunk_records_.begin(); it != chunk_records_.end(); ) {
                auto &record = it->second;
                if( record.generation != generation ) {
                    const auto &p = it->first;
                    static_draw_pages_.erase( tripoint_abs_ms( p.x() * chunk_width, p.y() * chunk_width, p.z() ) );
                    it = chunk_records_.erase( it );
                } else {
                    auto &bucket = chunks[record.index];
                    highest_chunk_z_ = std::max( highest_chunk_z_, bucket.anchor.z() );
                    bucket.shore = shore.shore_in( it->first );
                    if( bucket.duplicate_cells ) {
                        static_draw_pages_.erase( bucket.anchor );
                    } else if( sliding ) {
                        // Keep the built GPU draw records of the overlap.
                        // Never promote stale, changed or newly exposed pages.
                        const auto it = static_draw_pages_.find( bucket.anchor );
                        if( it != static_draw_pages_.end() && it->second.generation == prior &&
                            it->second.shore == bucket.shore ) {
                            it->second.generation = generation;
                        }
                    }
                    if( !bucket.recipes ) {
                        record.recipes.reset();
                    }
                    ++it;
                }
            }
            return prepared.has_value();
        }

        std::unique_ptr<fp3d_terrain_worker> background_;
        std::optional<fp3d_terrain_worker::key> staged_geometry_;
        fp3d_terrain_worker::hints_ptr staged_hints_;
        std::unordered_map<size_t, opening_orientation> orientations_;
        instance_group_map model_groups_;
        unsigned page_revision_ = 0;
        const bool retain_recipes_;
        const bool cache_static_draws_;
        std::optional<static_draw_layout> static_draw_layout_;
        std::unordered_map<tripoint_abs_ms, static_draw_page> static_draw_pages_;
        std::map<model_key, std::uint32_t> static_draw_keys_;
        std::vector<std::uint32_t> dimmed_models_; // canonical dry ID -> dimmed ID + 1
        std::unordered_map<std::string, wall_floor_art> wall_floor_materials_;
        std::tuple<unsigned, size_t, bool> wall_floor_layout_{};
        uint64_t chunk_generation_ = 0;
        int highest_chunk_z_ = std::numeric_limits<int>::min();
        std::unordered_map<tripoint_abs_ms, chunk_record> chunk_records_;
        unsigned geometry_generation_ = 0;
        unsigned terrain_layout_generation_ = 0;
        const fp3d_snapshot::cell *allocation_ = nullptr;
        size_t cell_count_ = 0;
        bool landscape_ = false;
        bool roofs_current_ = false;
};

inline std::optional<std::array<float, 3>> solid_furniture_color( fp3d_furniture::kind shape,
        unsigned index )
{
    using kind = fp3d_furniture::kind;
    using rgb = std::array<float, 3>;
    constexpr rgb dark_steel{ .27f, .32f, .36f };
    constexpr rgb steel{ .56f, .61f, .64f };
    constexpr rgb silver{ .76f, .83f, .86f };
    constexpr rgb enamel{ .90f, .92f, .90f };
    constexpr rgb blue{ .10f, .31f, .76f };
    constexpr rgb dark_blue{ .10f, .18f, .35f };

    // These meshes use solid part colors because the sprites already have
    // painted holes, shadows and perspective that would double the 3D detail.
    switch( shape ) {
        case kind::udp_dish: {
            constexpr std::array<rgb, 5> parts{ silver, steel, enamel, steel, enamel };
            return parts[index];
        }
        case kind::udp_ct: {
            constexpr std::array<rgb, 6> parts{ steel, enamel, dark_steel, silver, steel, silver };
            return parts[index];
        }
        case kind::udp_autodoc: {
            constexpr rgb green{ .28f, .65f, .40f };
            constexpr std::array<rgb, 14> parts{
                steel, enamel, dark_steel, green, silver, green, green,
                dark_steel, steel, dark_steel, steel, dark_steel, steel, silver
            };
            return parts[index];
        }
        case kind::udp_heavy_lathe: {
            constexpr std::array<rgb, 16> parts{
                dark_steel, steel, steel, silver, silver, dark_steel, steel, silver,
                steel, dark_steel, silver, dark_steel, steel, silver, steel, dark_steel
            };
            return parts[index];
        }
        case kind::udp_arcade: {
            constexpr rgb screen{ .065f, .10f, .13f };
            constexpr rgb red{ .78f, .14f, .16f };
            constexpr rgb amber{ .93f, .66f, .16f };
            constexpr std::array<rgb, 14> parts{
                dark_blue, blue, blue, blue, blue, screen, dark_steel, steel,
                red, amber, red, dark_blue, blue, dark_steel
            };
            return parts[index];
        }
        case kind::udp_windmill_real:
            return index >= 14 && index < 18 ? silver : index >= 12 ? steel : dark_steel;
        case kind::mailbox: {
            constexpr rgb wood{ .43f, .32f, .23f };
            constexpr rgb red{ .64f, .15f, .12f };
            constexpr rgb flag{ .89f, .26f, .17f };
            constexpr std::array<rgb, 10> parts{
                wood, wood, red, red, red, red, wood, flag, flag, silver
            };
            return parts[index];
        }
        case kind::udp_coal_forge: {
            constexpr rgb brick{ .35f, .23f, .16f };
            constexpr rgb coal{ .27f, .14f, .095f };
            constexpr rgb ember{ .67f, .27f, .095f };
            constexpr std::array<rgb, 11> parts{
                brick, brick, brick, brick, brick, coal, coal, ember, coal, ember, coal
            };
            return parts[index];
        }
        case kind::udp_vertical_bandsaw: {
            constexpr rgb brass{ .79f, .59f, .18f };
            constexpr std::array<rgb, 10> parts{
                dark_steel, dark_steel, steel, dark_steel, steel, silver, steel, brass, dark_steel, brass
            };
            return parts[index];
        }
        case kind::udp_sandbag_low: {
            constexpr rgb canvas{ .53f, .45f, .28f };
            constexpr rgb lit_canvas{ .69f, .60f, .40f };
            return index < 2 ? canvas : lit_canvas;
        }
        case kind::udp_compressor: {
            constexpr rgb tank{ .25f, .48f, .60f };
            constexpr rgb motor{ .19f, .28f, .40f };
            constexpr rgb green{ .33f, .70f, .46f };
            constexpr std::array<rgb, 14> parts{
                tank, tank, tank, dark_steel, dark_steel, steel, motor, dark_blue, motor,
                steel, dark_steel, silver, dark_steel, green
            };
            return parts[index];
        }
        case kind::udp_stone_statue:
            return index < 3 ? rgb{ .48f, .46f, .40f } : rgb{ .67f, .66f, .59f };
        case kind::udp_diesel_unit: {
            constexpr rgb red{ .69f, .24f, .17f };
            constexpr rgb orange{ .83f, .34f, .23f };
            constexpr std::array<rgb, 16> parts{
                dark_steel, dark_steel, dark_steel, dark_steel, red, orange, steel, steel,
                steel, steel, steel, steel, dark_steel, red, steel, dark_steel
            };
            return parts[index];
        }
        case kind::udp_hammock:
            return index < 2 ? rgb{ .47f, .32f, .20f } : rgb{ .75f, .77f, .74f };
        case kind::udp_mixer: {
            constexpr rgb green{ .30f, .52f, .49f };
            constexpr rgb red{ .78f, .28f, .22f };
            constexpr std::array<rgb, 10> parts{
                dark_steel, green, green, green, silver, steel, steel, dark_steel, red, red
            };
            return parts[index];
        }
        case kind::udp_treadmill: {
            constexpr rgb belt{ .15f, .17f, .19f };
            constexpr std::array<rgb, 12> parts{
                dark_steel, belt, steel, steel, dark_steel, steel, steel, dark_steel,
                dark_steel, dark_steel, belt, dark_steel
            };
            return parts[index];
        }
        case kind::udp_ball_machine:
            return index < 2 ? rgb{ .44f, .46f, .40f } : index == 2 ? dark_steel : steel;
        case kind::udp_bellows: {
            constexpr rgb leather{ .41f, .24f, .13f };
            constexpr rgb timber{ .66f, .39f, .17f };
            constexpr std::array<rgb, 6> parts{ leather, timber, timber, steel, dark_steel, timber };
            return parts[index];
        }
        case kind::udp_brazier:
            return index == 0 ? steel : dark_steel;
        default:
            return std::nullopt;
    }
}

inline void emit_glass_shards( fp3d_geometry::mesh &mesh, float x, float z, float y,
                               float width, bool turned, bool clear_glass = false )
{
    std::vector<fp3d_geometry::draw_range> ranges;
    fp3d_geometry::primitive_mesh_sink glass( mesh, ranges );
    glass.begin( fp3d_geometry::primitive::triangles );
    if( !clear_glass ) {
        glass.color( .59f, .82f, .89f );
    }
    for( float side : { -1.f, 1.f } ) {
        glass.normal( turned ? side : 0.f, 0.f, turned ? 0.f : side );
        for( const auto &shard : std::array<std::array<float, 4>, 3>{ {
                 { -.48f, -.28f, -.44f, .27f }, { -.20f, .04f, -.07f, .11f },
                 { .24f, .48f, .42f, .36f }
             } } ) {
            const auto point = [&]( float along, float up ) {
                const float d = width * along;
                glass.point( x + ( turned ? 0.f : d ), y + up, z + ( turned ? d : 0.f ) );
            };
            const bool forward = turned ? side < 0.f : side > 0.f;
            point( shard[forward ? 0 : 1], 0.f );
            point( shard[forward ? 1 : 0], 0.f );
            point( shard[2], shard[3] );
        }
    }
    glass.end();
}

inline void emit_model( const model_key &model, fp3d_geometry::mesh &mesh )
{
    using furniture_kind = fp3d_furniture::kind;
    const std::optional<fp3d_materials::uv_rect> unit_uv = fp3d_materials::uv_rect{ 0, 0, 1, 1 };
    fp3d_geometry::quad_mesh_sink sink( mesh );
    const size_t first_vertex = mesh.vertices.size();
    const auto box = [&]( const fp3d_furniture::part &part, bool top = true ) {
        if( fp3d_models::undead() && top && model.type != shape::glass_barrier &&
            part.width > 0 && part.depth > 0 && part.top > part.bottom ) {
            std::vector<fp3d_geometry::draw_range> ranges;
            fp3d_geometry::primitive_mesh_sink frame( mesh, ranges );
            fp3d_geometry::udp_solid( frame, part, { unit_uv, unit_uv, unit_uv } );
            return;
        }
        fp3d_geometry::box_faces( sink, part.x, part.z, part.width, part.depth,
                                  part.bottom, part.top, unit_uv, false,
                                  static_cast<const fp3d_materials::furniture_uv *>( nullptr ), top );
    };
    if( model.type == shape::radio_tower ) {
        fp3d_geometry::radio_tower_beams( fp3d_camera::floor_height,
        [&]( float x0, float y0, float z0, float x1, float y1, float z1, float thickness, bool painted ) {
            if( painted ) {
                sink.color( .68f, .15f, .14f );
            } else {
                sink.color( .56f, .60f, .65f );
            }
            fp3d_geometry::structural_beam( sink, { x0, y0, z0 }, { x1, y1, z1 }, thickness );
        } );
        sink.color( 1, 1, 1 );
    } else if( model.type == shape::ceiling ) {
        fp3d_geometry::floor_face( sink, 0, 0, 0, *unit_uv, .5f, true );
    } else if( model.type == shape::water ) {
        fp3d_geometry::floor_face( sink, 0, 0, 0, *unit_uv, .5f );
        if( model.param_x > 0 && model.param_y > 0 ) {
            for( size_t i = first_vertex; i < mesh.vertices.size(); ++i ) {
                auto &p = mesh.vertices[i].position;
                p[0] *= model.param_x;
                p[2] *= model.param_y;
            }
        }
    } else if( model.type == shape::pit ) {
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_geometry::primitive_mesh_sink surface( mesh, ranges );
        surface.begin( fp3d_geometry::primitive::triangles );
        fp3d_pit::triangles( model.fence_links, [&]( const auto &a, const auto &b, const auto &c ) {
            const fp3d_pit::point u{ b[0] - a[0], b[1] - a[1], b[2] - a[2] };
            const fp3d_pit::point v{ c[0] - a[0], c[1] - a[1], c[2] - a[2] };
            const fp3d_pit::point normal{ v[1] * u[2] - v[2] * u[1], v[2] * u[0] - v[0] * u[2],
                                        v[0] * u[1] - v[1] * u[0] };
            const float length = std::hypot( normal[0], normal[1], normal[2] );
            surface.normal( normal[0] / length, normal[1] / length, normal[2] / length );
            for( const auto *p : { &a, &b, &c } ) {
                surface.texcoord( ( *p )[0] + .5f, ( *p )[2] + .5f );
                surface.point( ( *p )[0], ( *p )[1], ( *p )[2] );
            }
        }, model.param_x < 0 ? model.param_x : fp3d_pit::bottom );
        surface.end();
    } else if( model.type == shape::floor ) {
        fp3d_geometry::box_faces( sink, 0, 0, 1, 1, model.building_height, 0, unit_uv, false,
                                  static_cast<const fp3d_materials::furniture_uv *>( nullptr ), true );
        if( !model.metal_deck ) {
            fp3d_geometry::floor_face( sink, 0, 0, model.building_height, *unit_uv, .5f, true );
        }
        if( fp3d_stone::ground( model.terrain_id ) ) {
            fp3d_stone::scatter( mesh, model.terrain_id );
        }
    } else if( model.type == shape::ramp ) {
        fp3d_geometry::ramp_face( sink, 0, 0, *unit_uv,
                                  fp3d_ramp::surface{ 0, model.param_x, model.param_y } );
    } else if( model.type == shape::climb ) {
        fp3d_snapshot::cell profile;
        profile.kind = model.door_kind;
        profile.goes_up = model.param_x > 0;
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_geometry::primitive_mesh_sink climb( mesh, ranges );
        const fp3d_materials::furniture_uv material{ unit_uv, unit_uv, unit_uv };
        for( const auto &part : fp3d_snapshot::climb_parts( profile ) ) {
            if( part.round ) {
                fp3d_geometry::round_furniture_part( climb, part, material, 1.f );
            } else {
                climb.begin( fp3d_geometry::primitive::quads );
                fp3d_geometry::box_faces( climb, part.x, part.z, part.width, part.depth,
                                          part.bottom, part.top, unit_uv, false, &material, true );
                climb.end();
            }
        }
    } else if( model.type == shape::built_terrain || model.type == shape::fence ||
               model.type == shape::chain_gate || model.type == shape::glass_barrier ||
               model.type == shape::barrier_pane ) {
        std::array<bool, 4> links{};
        for( size_t i = 0; i < links.size(); ++i ) { links[i] = model.fence_links & ( 1u << i ); }
        if( model.type == shape::glass_barrier || model.type == shape::barrier_pane ) {
            const bool broken = fp3d_snapshot::broken_glass_wall( model.terrain_id );
            const auto parts = fp3d_snapshot::glass_barrier_parts(
                                   model.terrain_id == "t_glass_railing", links, model.upper_floor, broken );
            const bool shutter = fp3d_scene::closed_glass_shutter( model.terrain_id );
            for( const auto &part : parts ) {
                if( part.glass && model.type == shape::barrier_pane ) {
                    const bool along_x = part.width > part.depth;
                    const float dx = along_x ? part.width * .5f : 0.f;
                    const float dz = along_x ? 0.f : part.depth * .5f;
                    const auto pane_face = [&]( float side, float offset ) {
                        const float x = part.x + ( along_x ? 0.f : offset );
                        const float z = part.z + ( along_x ? offset : 0.f );
                        const float winding = shutter && !along_x ? -side : side;
                        sink.normal( along_x ? 0.f : side, 0.f, along_x ? side : 0.f );
                        sink.point( x - winding * dx, part.bottom, z - winding * dz );
                        sink.point( x + winding * dx, part.bottom, z + winding * dz );
                        sink.point( x + winding * dx, part.top, z + winding * dz );
                        sink.point( x - winding * dx, part.top, z - winding * dz );
                    };
                    if( shutter ) {
                        pane_face( -1.f, -.012f );
                        pane_face( 1.f, .012f );
                    } else {
                        pane_face( 1.f, 0.f );
                    }
                } else if( model.type == shape::glass_barrier && !part.glass ) {
                    // The underside of the ceiling closes the post and top rail.
                    box( part, broken || !model.upper_floor || part.top < parts.front().top );
                } else if( model.type == shape::glass_barrier && shutter ) {
                    // The opaque shutter sits between the two glass faces.
                    sink.color( .29f, .39f, .45f );
                    box( part );

                    const bool along_x = part.width > part.depth;
                    const float span = std::max( part.width, part.depth );
                    sink.color( .72f, .75f, .77f );
                    for( int col = 1; col < 4; ++col ) {
                        const float offset = span * ( col / 4.f - .5f );
                        box( { part.x + ( along_x ? offset : 0.f ),
                               part.z + ( along_x ? 0.f : offset ),
                               along_x ? .022f : .052f, along_x ? .052f : .022f, part.bottom, part.top } );
                    }
                    for( int row = 1; row < 18; ++row ) {
                        const float y = part.bottom + ( part.top - part.bottom ) * row / 18.f;
                        box( { part.x, part.z, along_x ? span : .058f, along_x ? .058f : span,
                               y - .014f, y + .014f } );
                    }
                    sink.color( 1.f, 1.f, 1.f );
                } else if( model.type == shape::glass_barrier && !model.clear_glass && broken ) {
                    emit_glass_shards( mesh, part.x, part.z, part.bottom,
                                       std::max( part.width, part.depth ), part.depth > part.width );
                }
            }
        } else if( model.type == shape::built_terrain ) {
            if( fp3d_snapshot::is_connected_fence_prop( model.terrain_id ) ) {
                for( const auto &part : fp3d_snapshot::terrain_model_parts( model.terrain_id, links ) ) {
                    if( part.glass ) {
                        const bool along_x = part.width > part.depth;
                        const float dx = along_x ? part.width * .5f : 0.f;
                        const float dz = along_x ? 0.f : part.depth * .5f;
                        fp3d_geometry::wire_lattice( sink, part.x - dx, part.z - dz, part.x + dx,
                                                     part.z + dz, part.bottom, part.top );
                    } else if( part.roll != 0.f ) {
                        const float mid = ( part.top + part.bottom ) * .5f;
                        const float half = ( part.top - part.bottom ) * .5f;
                        const float offset = std::copysign( half * .454f, part.x + part.z );
                        const float dx = part.width < part.depth ? offset : 0.f;
                        const float dz = part.width < part.depth ? 0.f : offset;
                        fp3d_geometry::structural_beam( sink, { part.x - dx, mid + half * .89f, part.z - dz },
                                                       { part.x + dx, mid - half * .89f, part.z + dz }, .026f );
                    } else {
                        box( part );
                    }
                }
            } else if( const auto *prop = fp3d_furniture::world_prop( model.terrain_id ) ) {
                if( prop->shape == furniture_kind::prop_earth_slope ) {
                    // Native slope transitions occupy a single cell. Only the lower
                    // storey owns the incline, the upper one owns the rim.
                    const auto patch = fp3d_materials::lookup_furniture_gpu( model.terrain_id, 0 ).side;
                    const auto uv = patch.value_or( *unit_uv );
                    constexpr float h = fp3d_camera::floor_height;
                    fp3d_geometry::ramp_face( sink, 0, 0, uv, fp3d_ramp::surface{ h / 2, 0, -h } );
                    sink.normal( 0, 0, -1 );
                    for( float x : { -.5f, .5f } ) {
                        const float u = x < 0 ? uv.left : uv.right;
                        for( float y : { x < 0 ? 0.f : h, x < 0 ? h : 0.f } ) {
                            sink.texcoord( u, y == 0 ? uv.bottom : uv.top );
                            sink.point( x, y, -.5f );
                        }
                    }
                    std::vector<fp3d_geometry::draw_range> ranges;
                    fp3d_geometry::primitive_mesh_sink sides( mesh, ranges );
                    sides.begin( fp3d_geometry::primitive::triangles );
                    for( float x : { -.5f, .5f } ) {
                        sides.normal( 2 * x, 0, 0 );
                        sides.texcoord( uv.left, uv.bottom );
                        sides.point( x, 0, -.5f );
                        sides.texcoord( x < 0 ? uv.right : uv.left, x < 0 ? uv.bottom : uv.top );
                        sides.point( x, x < 0 ? 0 : h, x < 0 ? .5f : -.5f );
                        sides.texcoord( x < 0 ? uv.left : uv.right, x < 0 ? uv.top : uv.bottom );
                        sides.point( x, x < 0 ? h : 0, x < 0 ? -.5f : .5f );
                    }
                    sides.end();
                    return;
                }
                model_key geometry{ shape::furniture };
                geometry.furniture_id = model.terrain_id;
                geometry.furniture_shape = prop->shape;
                emit_model( geometry, mesh );
            } else {
                for( const auto &part : fp3d_snapshot::terrain_model_parts( model.terrain_id, links, model.door_swing ) ) {
                    box( part );
                }
            }
        } else if( model.type == shape::fence ) {
            const bool posts_only = model.terrain_id == "t_chainfence_posts" ||
                                    model.terrain_id == "t_chickenwire_fence_post" ||
                                    model.terrain_id == "t_fence_post";
            const auto parts = fp3d_snapshot::fence_parts( links, posts_only );
            if( !parts.empty() ) {
                const auto &post = parts.front();
                box( post );
                box( { 0, 0, .077f, .077f, 1.96f, 2.02f } );
                for( size_t i = 1; i < parts.size(); ++i ) {
                    const auto &span = parts[i];
                    box( { span.x, span.z, std::max( span.width, .03f ), std::max( span.depth, .03f ),
                           1.86f, 1.915f } );
                    box( { span.x, span.z, std::max( span.width, .025f ), std::max( span.depth, .025f ),
                           .11f, .145f } );
                    sink.color( .68f, .70f, .69f );
                    fp3d_geometry::wire_lattice( sink, span.x - span.width / 2, span.z - span.depth / 2,
                                                 span.x + span.width / 2, span.z + span.depth / 2, .13f, 1.83f );
                    sink.color( 1, 1, 1 );
                }
            }
        } else {
            const bool along_x = fp3d_snapshot::chain_gate_along_x( links );
            for( const auto &part : fp3d_snapshot::chain_gate_parts( model.terrain_id, true, model.door_swing ) ) {
                box( along_x ? part : fp3d_furniture::rotated( part, 1 ) );
            }
            const bool open = fp3d_snapshot::fence_gate_open( model.terrain_id );
            const auto orient = [&]( float u, float y ) -> fp3d_geometry::structure_point {
                const float x = open ? -.425f : -.425f + u;
                const float z = open ? model.door_swing * u : 0.f;
                return along_x ? fp3d_geometry::structure_point{ x, y, z } :
                       fp3d_geometry::structure_point{ -z, y, x };
            };
            const auto a = orient( .055f, .24f );
            const auto b = orient( .705f, 1.80f );
            sink.color( .68f, .70f, .69f );
            fp3d_geometry::wire_lattice( sink, a[0], a[2], b[0], b[2], .20f, 1.85f );
            sink.color( 1, 1, 1 );
        }
    } else if( model.type == shape::door ) {
        for( const auto &part : fp3d_snapshot::door_parts( model.door_kind ) ) {
            if( part.x * model.door_partner_side > 0.f ) {
                continue;
            }
            const auto uv = fp3d_geometry::damaged_door_uv( *unit_uv, part,
                            fp3d_camera::floor_height );
            const fp3d_materials::furniture_uv faces{ uv, uv, uv };
            if( fp3d_models::undead() && model.door_kind != kind::damaged_door ) {
                box( part, fp3d_scene::door_part_owns_cap( part.top, model.upper_floor ) );
                continue;
            }
            fp3d_geometry::box_faces( sink, part.x, part.z, part.width, part.depth,
                                      part.bottom, part.top, unit_uv, false,
                                      model.door_kind == kind::damaged_door ? &faces : nullptr,
                                      fp3d_scene::door_part_owns_cap( part.top, model.upper_floor ) );
        }
        if( model.glass_door ) {
            const auto leaf_box = [&]( fp3d_furniture::part part ) {
                box( model.door_swing ? fp3d_snapshot::swing_door_part( part, model.door_swing ) : part );
            };
            if( model.door_swing ) {
                for( auto part : fp3d_snapshot::door_parts( kind::glass ) ) {
                    part.width *= .88f;
                    part.x *= .88f;
                    part.bottom = std::max( .045f, part.bottom );
                    part.top = std::min( 2.09f, part.top );
                    leaf_box( part );
                }
            }
            for( float side : { -1.f, 1.f } ) {
                leaf_box( { .30f, side * .105f, .055f, .055f, 1.f, 1.36f } );
                for( float y : { 1.015f, 1.315f } ) {
                    leaf_box( { .30f, side * .07f, .065f, .10f, y, y + .03f } );
                }
            }
        } else if( model.door_swing ) {
            box( fp3d_snapshot::swing_door_part( { 0, 0, .88f, .075f, .035f, 2.09f },
                                                 model.door_swing, model.door_partner_side < 0 ) );
        } else if( !model.clear_glass && fp3d_snapshot::broken_glass_door( model.terrain_id ) ) {
            emit_glass_shards( mesh, 0, 0, .025f, .84f, false );
        }
    } else if( model.type == shape::window ) {
        fp3d_geometry::window_frame<fp3d_materials::furniture_uv>( sink, unit_uv,
                fp3d_camera::floor_height, model.upper_floor );
        if( fp3d_models::undead() ) {
            // Keep the clear opening identical to the pane and picking bounds.
            box( { 0, 0, 1, .29f, .83f, .901f } );
            box( { 0, 0, 1, .24f, 2.099f, 2.16f } );
        }
    } else if( model.type == shape::glass_shards ) {
        if( fp3d_snapshot::broken_glass_wall( model.terrain_id ) ) {
            std::array<bool, 4> links{};
            for( size_t i = 0; i < links.size(); ++i ) {
                links[i] = model.fence_links & ( 1u << i );
            }
            for( const auto &part : fp3d_snapshot::glass_barrier_parts( false, links, model.upper_floor, true ) ) {
                if( part.glass ) {
                    emit_glass_shards( mesh, part.x, part.z, part.bottom,
                                       std::max( part.width, part.depth ), part.depth > part.width, true );
                }
            }
        } else if( fp3d_snapshot::broken_glass_door( model.terrain_id ) ) {
            emit_glass_shards( mesh, 0, 0, .025f, .84f, false, true );
        } else {
            emit_glass_shards( mesh, 0, 0, .899f, .82f, false, model.clear_glass );
        }
    } else if( model.type == shape::curtain ) {
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_geometry::primitive_mesh_sink curtain( mesh, ranges );
        fp3d_geometry::window_face( curtain, unit_uv, .42f, .9f, 2.1f );
    } else if( model.type == shape::stair_stringers ) {
        for( float x : { .04f, .46f } ) {
            fp3d_geometry::structural_beam( sink, { x, fp3d_camera::floor_height, -.5f },
                                           { x, 0.f, .5f }, .07f );
        }
    } else if( model.type == shape::stairs ) {
        fp3d_snapshot::cell profile;
        profile.stairs = fp3d_snapshot::stair_section{ model.stair_rows, 1, model.stair_south, 0 };
        for( const auto &part : fp3d_snapshot::stair_parts( profile ) ) {
            box( part );
        }
    } else if( model.type == shape::pad ) {
        fp3d_geometry::floor_face( sink, 0, 0, .015f, *unit_uv, model.param_x > 0 ? model.param_x * .5f : .5f );
    } else if( model.type == shape::landscape_ground ) {
        fp3d_geometry::floor_face( sink, 0, 0, 0, *unit_uv, .5f );
        for( size_t i = first_vertex; i < mesh.vertices.size(); ++i ) {
            auto &p = mesh.vertices[i].position;
            p[0] *= model.param_x;
            p[2] *= model.param_y;
        }
    } else if( model.type == shape::landscape_facade ||
               model.type == shape::landscape_facade_tiled ) {
        fp3d_geometry::box_faces( sink, 0, 0, model.param_x, model.param_y, 0,
                                  model.building_height, unit_uv,
                                  model.type == shape::landscape_facade_tiled,
                                  static_cast<const fp3d_materials::furniture_uv *>( nullptr ), false, model.fence_links );
    } else if( model.type == shape::plant || model.type == shape::grass ) {
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_geometry::primitive_mesh_sink foliage( mesh, ranges );
        foliage.textured( true );
        fp3d_geometry::crossed_plant( foliage, 0, 0, model.param_x,
                                     model.type == shape::grass, *unit_uv, 0.f, model.param_y );
    } else if( model.type == shape::kiln_fire ) {
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_geometry::primitive_mesh_sink fire( mesh, ranges );
        fire.begin( fp3d_geometry::primitive::triangles );
        fp3d_geometry::kiln_fire_vertices( [&]( float x, float y, float z, float r, float g, float b, float a ) {
            fire.color( r, g, b, a );
            fire.point( x, y, z );
        } );
        fire.end();
    } else if( model.type == shape::furniture && fp3d_models::undead() && fp3d_stone::furniture_art( model.furniture_id ).source ) {
        fp3d_stone::cluster( mesh, model.furniture_id, fp3d_furniture::item_surface( model.furniture_shape ) );
    } else if( model.type == shape::furniture || model.type == shape::furniture_glass ||
               model.type == shape::furniture_light_head ) {
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_geometry::primitive_mesh_sink furniture( mesh, ranges );
        unsigned part_index = 0;
        const bool use_paint = fp3d_models::family() ||
                               ( fp3d_models::undead() && solid_furniture_color( model.furniture_shape, 0 ) &&
                                 fp3d_materials::has_undead_panels( model.furniture_id ) );
        for( const auto &original : fp3d_models::object_parts( model.furniture_shape, model.furniture_id ) ) {
            const unsigned index = part_index++;
            const auto segment = model.bed_links ?
                                 fp3d_furniture::bed_segment_part( model.furniture_shape, index, model.bed_links ) :
                                 std::optional<fp3d_furniture::part>( original );
            if( !segment ) {
                continue;
            }
            const auto &part = *segment;
            if( part.glass != ( model.type == shape::furniture_glass ) ) {
                continue;
            }
            const bool lamp_head = model.furniture_shape == furniture_kind::street_light &&
                                   index >= 3;
            if( lamp_head != ( model.type == shape::furniture_light_head ) ||
                ( lamp_head && ( index >= 4 ) != ( model.param_x > 0 ) ) ) {
                continue;
            }
            if( fp3d_models::undead() && model.furniture_shape == furniture_kind::udp_stop_sign ) {
                const bool post = index == 0;
                const bool red = index == 2;
                furniture.color( red ? .78f : post ? .62f : .94f,
                                 red ? .045f : post ? .65f : .94f,
                                 red ? .035f : post ? .68f : .90f );
            }
            if( fp3d_models::undead() && model.furniture_shape == furniture_kind::udp_dish && index == 2 ) {
                fp3d_geometry::satellite_reflector( furniture, part );
                furniture.color( .60f, .62f, .65f );
                furniture.begin( fp3d_geometry::primitive::quads );
                    fp3d_geometry::structural_beam( furniture, { 0.f, 1.31f, .375f },
                                               { 0.f, 1.74f, .42f }, .043f );
                furniture.end();
                continue;
            }
            const auto *prop = fp3d_furniture::world_prop( model.furniture_id );
            const auto solid = prop || use_paint ? std::nullopt :
                               solid_furniture_color( model.furniture_shape, index );
            const auto faces = solid ? fp3d_materials::furniture_uv{} :
                               fp3d_materials::lookup_furniture_gpu( model.furniture_id, index );
            if( solid ) {
                furniture.color( ( *solid )[0], ( *solid )[1], ( *solid )[2] );
            }
            if( !faces.side ) {
                switch( model.furniture_shape ) {
                    case furniture_kind::cardboard_fort:
                        if( index < 5 ) {
                            const float shade = index % 2 == 0 ? .64f : .53f;
                            furniture.color( shade, shade + .035f, shade + .085f );
                        } else {
                            furniture.color( .83f, .82f, .80f );
                        }
                        break;
                    case furniture_kind::stone_slab:
                        furniture.color( .56f, .55f, .53f );
                        break;
                    case furniture_kind::beaded_curtain:
                    case furniture_kind::open_beaded_curtain:
                        furniture.color( .45f, .26f, .11f );
                        break;
                    case furniture_kind::building_rubble:
                        if( index == 3 || index == 4 ) {
                            furniture.color( .49f, .25f, .16f );
                        } else if( index == 5 || index == 6 ) {
                            furniture.color( .35f, .35f, .33f );
                        } else {
                            furniture.color( .56f, .53f, .48f );
                        }
                        break;
                    default:
                        break;
                }
            }
            if( !fp3d_models::undead() && faces.side ) {
                furniture.color( 1.f, 1.f, 1.f );
            } else if( model.furniture_shape == furniture_kind::prop_pit_bridge_glass && index >= 2 ) {
                furniture.color( .46f, 1.2f, 1.55f );
            } else if( model.furniture_shape == furniture_kind::prop_cache_pit && index != 0 ) {
                furniture.color( .24f, .24f, .26f );
            } else if( model.furniture_shape == furniture_kind::prop_fresnel && index < 4 ) {
                furniture.color( .32f, .36f, .39f );
            } else if( prop && prop->black_glass ) {
                furniture.color( .27f, .30f, .38f );
            } else if( !faces.side && prop ) {
                if( prop->shape == furniture_kind::prop_stump ) {
                    const bool cut = index == 0;
                    furniture.color( cut ? .52f : .37f, cut ? .38f : .26f, cut ? .23f : .18f );
                } else if( prop->shape == furniture_kind::gap_pot ) {
                    furniture.color( index == 2 ? .23f : .57f, index == 2 ? .15f : .31f,
                                     index == 2 ? .08f : .17f );
                } else {
                    furniture.color( .55f, .57f, .58f );
                }
            }
            if( !faces.side && model.furniture_shape == furniture_kind::udp_terminal ) {
                furniture.color( .19f, .20f, .21f );
            } else if( !faces.side && model.furniture_shape == furniture_kind::road_barricade ) {
                furniture.color( index >= 5 ? .53f : .86f, index >= 5 ? .33f : .34f,
                                 index >= 5 ? .21f : .12f );
            } else if( !faces.side && model.furniture_shape == furniture_kind::udp_air_conditioner ) {
                const float metal = index == 5 ? .22f : index == 1 ? .75f : .55f;
                furniture.color( metal, metal, metal );
            } else if( !faces.side && !part.glass &&
                       model.furniture_shape == furniture_kind::udp_water_purifier ) {
                const bool filter = index >= 5 && index < 20 && ( index - 5 ) % 5 == 0;
                const bool dial = index >= 5 && index < 20 && ( index - 5 ) % 5 == 4;
                furniture.color( dial ? .80f : filter ? .35f : .40f,
                                 dial ? .84f : filter ? .39f : .51f,
                                 dial ? .86f : filter ? .68f : .61f );
            }
            if( model.furniture_shape == furniture_kind::rack && !faces.side ) {
                if( index < 4 ) {
                    furniture.color( .37f, .38f, .40f );
                } else if( model.furniture_id == "f_rack_wood" ) {
                    furniture.color( .49f, .33f, .22f );
                } else {
                    furniture.color( .70f, .71f, .73f );
                }
            }
            if( model.furniture_shape == furniture_kind::entertainment_center && !faces.side ) {
                const bool backing = index == 4;
                furniture.color( backing ? .36f : .56f, backing ? .22f : .36f,
                                 backing ? .13f : .22f );
            }
            if( part.glass && model.clear_glass ) {
                furniture.color( 1.f, 1.f, 1.f );
            }
            if( model.furniture_shape == furniture_kind::building_rubble &&
                part.form == fp3d_furniture::part_form::rock ) {
                const auto start = mesh.vertices.size();
                fp3d_stone::stone( mesh, 117 + index, part.x, part.z, part.width, part.depth,
                                   part.bottom, part.top );
                for( size_t i = start; i < mesh.vertices.size(); ++i ) {
                    auto &v = mesh.vertices[i];
                    if( faces.side ) {
                        v.uv[0] = faces.side->left + v.uv[0] * ( faces.side->right - faces.side->left );
                        v.uv[1] = faces.side->top + v.uv[1] * ( faces.side->bottom - faces.side->top );
                    } else {
                        v.color = { .53f, .52f, .49f, 1.f };
                    }
                }
                continue;
            }
            if( fp3d_models::undead() && model.furniture_shape == furniture_kind::udp_mannequin ) {
                fp3d_mannequin::draw( furniture, index, faces );
                continue;
            }
            if( part.form != fp3d_furniture::part_form::standard ) {
                if( faces.side ) {
                    furniture.texcoord( ( faces.side->left + faces.side->right ) * .5f,
                                        ( faces.side->top + faces.side->bottom ) * .5f );
                }
                const auto first = mesh.vertices.size();
                fp3d_geometry::shaped_furniture_part( furniture, part );
                if( fp3d_models::undead() ) {
                    fp3d_geometry::udp_project_facets( mesh, first, part, faces );
                }
                continue;
            }
            if( part.sphere ) {
                if( fp3d_models::undead() ) {
                    fp3d_geometry::udp_globe( furniture, part, faces );
                } else {
                    fp3d_geometry::furniture_ellipsoid( furniture, part, faces );
                }
                continue;
            }
            if( model.furniture_shape == furniture_kind::floor_lamp && index == 3 ) {
                if( fp3d_models::undead() ) {
                    fp3d_geometry::udp_solid( furniture, part, faces, .39f );
                } else {
                    fp3d_geometry::round_furniture_part( furniture, part, faces, .39f );
                }
                continue;
            }
            if( part.round ) {
                if( model.furniture_shape == furniture_kind::beaded_curtain ||
                    model.furniture_shape == furniture_kind::open_beaded_curtain ) {
                    if( fp3d_models::undead() ) {
                        fp3d_geometry::udp_solid( furniture, part, faces, .88f );
                    } else {
                        fp3d_geometry::round_furniture_part<8>( furniture, part, faces, .88f );
                    }
                } else if( part.hollow && part.horizontal ) {
                    // The standard ring opens towards +Z. Rotate the aperture
                    // onto the horizontal plane for hatches and drain collars.
                    auto ring = part;
                    ring.x = ring.z = 0;
                    ring.bottom = -.5f * part.depth;
                    ring.top = -ring.bottom;
                    ring.depth = part.top - part.bottom;
                    const size_t first = mesh.vertices.size();
                    if( fp3d_models::undead() ) {
                        auto lip = faces;
                        lip.front = faces.top;
                        fp3d_geometry::udp_ring( furniture, ring, lip );
                    } else {
                        fp3d_geometry::furniture_hollow_ring( furniture, ring, faces );
                    }
                    for( size_t i = first; i < mesh.vertices.size(); ++i ) {
                        auto &v = mesh.vertices[i];
                        const auto [x, y, z] = v.position;
                        const auto [nx, ny, nz] = v.normal;
                        v.position = { part.x + x, ( part.top + part.bottom ) * .5f + z, part.z - y };
                        v.normal = { nx, nz, -ny };
                    }
                } else if( part.hollow ) {
                    if( fp3d_models::undead() ) {
                        fp3d_geometry::udp_ring( furniture, part, faces );
                    } else {
                        fp3d_geometry::furniture_hollow_ring( furniture, part, faces );
                    }
                } else if( part.horizontal ) {
                    const size_t first = mesh.vertices.size();
                    const auto cylinder = fp3d_geometry::horizontal_furniture_cylinder( part );
                    const auto caps = fp3d_geometry::horizontal_furniture_surfaces( faces );
                    if( fp3d_models::undead() && model.furniture_shape != furniture_kind::udp_stop_sign ) {
                        auto disc = cylinder;
                        disc.round = true;
                        fp3d_geometry::udp_solid( furniture, disc, caps );
                    } else {
                        fp3d_geometry::round_furniture_part( furniture, cylinder, caps, 1.f );
                    }
                    const float center = .5f * ( part.bottom + part.top );
                    for( size_t i = first; i < mesh.vertices.size(); ++i ) {
                        auto &vertex = mesh.vertices[i];
                        const auto [x, y, z] = vertex.position;
                        const auto [nx, ny, nz] = vertex.normal;
                        vertex.position = { part.x + x, center - z, part.z + y };
                        vertex.normal = { nx, -nz, ny };
                    }
                } else if( model.furniture_shape == furniture_kind::prop_pit_points ||
                           model.furniture_shape == furniture_kind::prop_pit_bridge_points ||
                           model.furniture_shape == furniture_kind::prop_pit_bridge_glass ) {
                    fp3d_geometry::round_furniture_part<6>( furniture, part, faces, .08f );
                } else if( fp3d_models::undead() ) {
                    float radius = 1.f;
                    if( model.furniture_shape == furniture_kind::gap_pot && index == 0 ) { radius = 1.42f; }
                    if( model.furniture_shape == furniture_kind::prop_stump ) { radius = index == 0 ? .79f : .42f; }
                    fp3d_geometry::udp_solid( furniture, part, faces, radius );
                } else if( model.furniture_shape == furniture_kind::gap_pot && index == 0 ) {
                    fp3d_geometry::round_furniture_part( furniture, part, faces, 1.42f );
                } else if( model.furniture_shape == furniture_kind::prop_stump ) {
                    fp3d_geometry::round_furniture_part( furniture, part, faces, index == 0 ? .79f : .42f );
                } else {
                    fp3d_geometry::round_furniture_part( furniture, part, faces, 1.f );
                }
                continue;
            }
            const bool rolled = std::abs( part.roll ) > .01f;
            auto p = part;
            if( rolled ) {
                p.x = p.z = 0;
                p.bottom = -.5f * ( part.top - part.bottom );
                p.top = -p.bottom;
            }
            const size_t first = mesh.vertices.size();
            const unsigned hidden_sides = p.width == 1.f && p.depth == 1.f ? model.bed_links : 0;
            if( fp3d_models::undead() && !p.glass && !hidden_sides ) {
                const bool soft = model.furniture_shape == furniture_kind::armchair ||
                                  model.furniture_shape == furniture_kind::sofa ||
                                  model.furniture_shape == furniture_kind::prop_cushion ||
                                  model.furniture_shape == furniture_kind::udp_mattress ||
                                  ( model.furniture_shape == furniture_kind::bed && index > 0 && index < 4 );
                fp3d_geometry::udp_solid( furniture, p, faces, 1.f, soft );
            } else {
                furniture.begin( fp3d_geometry::primitive::quads );
                fp3d_geometry::box_faces( furniture, p.x, p.z, p.width, p.depth, p.bottom, p.top,
                                          faces.side, false, &faces, true, hidden_sides );
                const auto uv = faces.side.value_or( *unit_uv );
                const float left = p.x - p.width / 2;
                const float right = p.x + p.width / 2;
                const float north = p.z - p.depth / 2;
                const float south = p.z + p.depth / 2;
                furniture.normal( 0, -1, 0 );
                furniture.texcoord( uv.left, uv.top );
                furniture.point( left, p.bottom, south );
                furniture.texcoord( uv.left, uv.bottom );
                furniture.point( left, p.bottom, north );
                furniture.texcoord( uv.right, uv.bottom );
                furniture.point( right, p.bottom, north );
                furniture.texcoord( uv.right, uv.top );
                furniture.point( right, p.bottom, south );
                furniture.end();
            }
            if( rolled ) {
                constexpr float radians_per_degree = .017453292519943295769f;
                const float sine = std::sin( part.roll * radians_per_degree );
                const float cosine = std::cos( part.roll * radians_per_degree );
                const float center = .5f * ( part.bottom + part.top );
                for( size_t i = first; i < mesh.vertices.size(); ++i ) {
                    auto &vertex = mesh.vertices[i];
                    const auto [x, y, z] = vertex.position;
                    const auto [nx, ny, nz] = vertex.normal;
                    vertex.position = { part.x + cosine * x - sine * y,
                                        center + sine * x + cosine * y, part.z + z };
                    vertex.normal = { cosine * nx - sine * ny, sine * nx + cosine * ny, nz };
                }
            }
        }
        if( fp3d_models::undead() && model.furniture_shape == furniture_kind::udp_stop_sign ) {
            furniture.color( .98f, .98f, .95f );
            furniture.begin( fp3d_geometry::primitive::quads );
            fp3d_geometry::stop_sign_letters( furniture );
            furniture.end();
        }
    } else if( ( model.type == shape::open_wall || model.type == shape::capped_wall ) &&
               fp3d_stone::wall( model.terrain_id ) ) {
        fp3d_stone::cliff( mesh, model.terrain_id, fp3d_camera::floor_height + model.param_x,
                           model.wall_hidden_sides, model.type == shape::capped_wall );
    } else {
        const float height = model.type == shape::obstacle ? 1.f :
                             fp3d_camera::floor_height + model.param_x;
        const bool wall = model.type == shape::capped_wall || model.type == shape::open_wall;
        const float width = wall ? fp3d_scene::wall_width : .98f;
        fp3d_geometry::box_faces( sink, 0, 0, width, width, 0, height, unit_uv, true,
                                  static_cast<const fp3d_materials::furniture_uv *>( nullptr ),
                                  model.type == shape::capped_wall || model.type == shape::obstacle,
                                  wall ? model.wall_hidden_sides : 0 );
    }
    if( ( model.type == shape::floor || model.type == shape::built_terrain ||
          model.type == shape::fence ) && ( model.param_x != 0 || model.param_y != 0 ) ) {
        for( size_t i = first_vertex; i < mesh.vertices.size(); ++i ) {
            auto &vertex = mesh.vertices[i];
            vertex.position[1] += model.param_x * vertex.position[0] + model.param_y * vertex.position[2];
            const auto [x, y, z] = vertex.normal;
            const float nx = x - model.param_x * y;
            const float nz = z - model.param_y * y;
            const float length = std::sqrt( nx * nx + y * y + nz * nz );
            vertex.normal = { nx / length, y / length, nz / length };
        }
    }
    for( unsigned turn = 0; turn < model.quarter_turns; ++turn ) {
        for( size_t i = first_vertex; i < mesh.vertices.size(); ++i ) {
            auto &vertex = mesh.vertices[i];
            vertex.position = { vertex.position[2], vertex.position[1], -vertex.position[0] };
            vertex.normal = { vertex.normal[2], vertex.normal[1], -vertex.normal[0] };
        }
    }
}

inline std::array<float, 3> iris_unit_sun( std::array<float, 3> sun );

inline std::array<float, 3> iris_shadow_direction( std::array<float, 3> sun )
{
    sun = iris_unit_sun( sun );
    if( sun[1] < 0.f ) {
        for( float &component : sun ) {
            component = -component;
        }
    }
    return sun;
}

inline constexpr float iris_shadow_radius = 96.f;

inline std::optional<prepared_world> prepare( const fp3d_snapshot::scene_snapshot &scene,
        const fp3d_camera::pose &pose, bool overhead, Uint32 width = 512, Uint32 height = 512,
        bool include_landscape = false, bool enable_local_lights = false,
        bool enable_local_shadows = false, bool enable_sun_shadow = false,
        const fp3d_scene::blueprint *blueprint = nullptr,
        const fp3d_targeting::edge_outline *target_outline = nullptr, terrain_index *cache = nullptr,
        bool reuse_material_slots = false,
        const fp3d_compositor::pickup_highlight *pickup = nullptr,
        const tripoint_abs_ms *peek_window = nullptr, float open_structure_opacity = 1.f,
        const fp3d_iris::material_id_map *iris_materials = nullptr,
        const fp3d_iris::material_id_map *iris_entities = nullptr,
        const fp3d_iris::material_id_map *iris_items = nullptr,
        const fp3d_iris::material_id_map *iris_water_materials = nullptr,
        bool iris_basic = false, bool clear_glass = false,
        const fp3d_iris::material_id_map *iris_shadow_materials = nullptr, bool replace_avatar = false,
        bool sort_avatar_transparency = false, bool iris_ground_cutout = false,
        fp3d_camera::offset avatar_offset = {}, bool external_avatar = false,
        bool draw_legacy_landscape = true,
        const std::vector<fp3d_horizons::visible_region> &horizons = {},
        int horizons_distance = 0, bool basic_native_lighting = false,
        const fp3d_camera::offset *rider_visual = nullptr, float avatar_opacity = 1.f,
        bool verified_iris_camera_coverage = false,
        fp3d_sprite_walk::tracker *sprite_walk = nullptr, uint64_t walk_time = 0,
        fp3d_creature_walk::tracker *creature_walk = nullptr,
        const fp3d_iris::shadow_limits *pack_shadow = nullptr, bool horizons_shadows = true,
        const fp3d_player_model::player_renderer *held_player = nullptr, bool animate_falls = false,
        bool animate_attacks = false, bool animate_deaths = false, bool animate_revival = false,
        bool peer_camera = false )
{
    if( !width || !height || width > 4096 || height > 4096 ) {
        return std::nullopt;
    }
    fp3d_regression::turn_probe timing( "gpu_prepare_materials" );
    using pickup_kind = fp3d_compositor::pickup_highlight::kind;
    std::optional<fp3d_snapshot::sprite> pickup_item;
    if( pickup && pickup->type == pickup_kind::item ) {
        pickup_item.emplace();
        pickup_item->kind = fp3d_snapshot::sprite_kind::item;
        pickup_item->position = pickup->tile;
        pickup_item->id = pickup->id;
        pickup_item->variant = pickup->variant;
        pickup_item->height = .7f;
    }
    const bool iris_opaque = iris_materials || iris_entities || iris_basic;
    // Pack material IDs apply to light transmission. The visible clear pane uses native blending.
    const auto clear_glass_id = clear_glass && iris_shadow_materials ?
                                fp3d_iris::glass_material_id( *iris_shadow_materials, "glass" ) :
                                std::nullopt;
    const bool use_iris_glass = clear_glass ? clear_glass_id.has_value() : iris_water_materials != nullptr;
    if( !reuse_material_slots ||
        ( iris_opaque && !fp3d_materials::lookup_gpu( fp3d_materials::solid_white_texture ) ) ||
        ( use_iris_glass && !fp3d_materials::lookup_gpu( fp3d_materials::iris_glass_texture ) ) ||
        ( iris_water_materials && !fp3d_materials::lookup_gpu( fp3d_materials::iris_water_bed_texture ) ) ) {
        fp3d_materials::prepare( scene, blueprint && blueprint->terrain ? &*blueprint->terrain : nullptr,
                                 pickup_item ? &*pickup_item : nullptr, use_iris_glass, iris_opaque,
                                 iris_water_materials != nullptr, horizons );
    }
    timing.stage( "gpu_prepare_view" );
    prepared_world result;
    result.width = width;
    result.height = height;
    result.overhead = overhead;
    result.iris_sun = { scene.sky.sun_x, scene.sky.sun_y, scene.sky.sun_z };
    result.iris_shadow_anchor = { static_cast<double>( scene.origin.x() ),
                                  static_cast<double>( scene.origin.z() ) * fp3d_camera::floor_height,
                                  static_cast<double>( scene.origin.y() ) };
    result.material_revision = fp3d_materials::revision();
    fp3d_gpu_camera_math::camera view;
    view.yaw_degrees = pose.yaw;
    view.pitch_degrees = pose.pitch;
    view.eye_east = pose.eye.x;
    view.eye_height = pose.eye.height;
    view.eye_south = pose.eye.y;
    view.aspect = static_cast<float>( width ) / height;
    view.horizontal_fov_degrees = fp3d_camera::horizontal_fov_degrees;
    view.near_clip = fp3d_camera::near_clip;
    result.far_clip = std::max( fp3d_camera::far_clip, horizons_distance + 160.f );
    result.horizons_distance = horizons_distance;
    result.horizons_shadows = horizons_shadows;
    const int fallback_radius = fp3d_snapshot::radius;
    const auto near_terrain = scene.camera_terrain_bounds.value_or( half_open_rectangle<point_abs_ms>(
                                  scene.origin.xy() - point( fallback_radius, fallback_radius ),
                                  scene.origin.xy() + point( fallback_radius + 1, fallback_radius + 1 ) ) );
    // Map tile coordinates name their centers. Mesh edges lie half a tile to the west/north.
    result.near_water_bounds = { near_terrain.p_min.x() - .5f, near_terrain.p_min.y() - .5f,
                                 near_terrain.p_max.x() - .5f, near_terrain.p_max.y() - .5f };
    view.far_clip = result.far_clip;
    const auto camera = fp3d_gpu_camera_math::clip_from_world( view );
    if( !camera ) return std::nullopt;
    result.camera = *camera;
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::steady_clock::now().time_since_epoch() ).count();
    const float lightning = fp3d_weather::flash( scene.weather, now );
    result.lightning_flash = lightning;
    const float clouds = std::clamp( scene.weather.clouds, 0.f, 1.f );
    const float daylight = std::clamp( scene.sky.daylight, 0.f, 1.f );
    const float wetness = scene.weather.particles == fp3d_weather::precipitation::rain ?
                          .64f * std::clamp( scene.weather.intensity, 0.f, 1.f ) : 0.f;
    const bool wet_pavement = wetness >= .02f;
    // Surface windows can reveal the sky even when the avatar is under a roof.
    if( include_landscape && scene.origin.z() >= 0 ) {
        auto &sky = result.sky.emplace();
        const auto &m = camera->elements;
        sky.right_daylight = { m[0], m[1], m[2], daylight };
        sky.up_twilight = { m[4], m[5], m[6], scene.sky.twilight };
        sky.forward_clouds = { m[12], m[13], m[14], clouds };
        sky.sun_moonlight = { scene.sky.sun_x, scene.sky.sun_y, scene.sky.sun_z, scene.sky.moonlight };
        sky.screen_flash_time = { 1.f / width, 1.f / height, lightning,
                                  ( now % 600000 ) / 1000.f };
        sky.star_cloud_mode[0] = daylight < .25f && clouds < 1 ? fp3d_gpu::sky_star_count : 0;
        sky.star_cloud_mode[1] = clouds > .05f ? fp3d_gpu::sky_cloud_count : 0;
    }
    const auto &direction = fp3d_base_light::direction;
    const float inv_length = 1.f / std::hypot( direction[0], direction[1], direction[2] );
    // Keep the original global and directional ambient contributions.
    result.base_light.direction_ambient = { direction[0] * inv_length, direction[1] * inv_length,
                                          direction[2] * inv_length,
                                          .2f + fp3d_base_light::ambient( daylight, clouds, lightning ) };
    result.base_light.direct_and_padding[0] = fp3d_base_light::direct;
    result.basic_native_lighting = basic_native_lighting;
    if( basic_native_lighting ) {
        const float length = std::hypot( scene.sky.sun_x, scene.sky.sun_y, scene.sky.sun_z );
        const bool visible = ( scene.origin.z() >= 0 || scene.sky.visible ) &&
                             scene.sky.sun_y > 0.f && length > .001f;
        if( visible ) {
            result.base_light.direction_ambient[0] = scene.sky.sun_x / length;
            result.base_light.direction_ambient[1] = scene.sky.sun_y / length;
            result.base_light.direction_ambient[2] = scene.sky.sun_z / length;
        }
        result.base_light.direct_and_padding[0] = visible ?
                .65f * daylight * ( 1.f - .65f * clouds ) : 0.f;
    }
    result.atmosphere.eye_and_light_count = { pose.eye.x, pose.eye.height, pose.eye.y, 0.f };
    const float fog_scale = overhead ?
                            std::max( 1.f, pose.eye.height / fp3d_camera::eye_height ) : 1.f;
    const auto fog = fp3d_weather::fog_parameters( scene.weather, scene.sky.daylight, lightning, fog_scale );
    if( fog.end > fog.start ) {
        result.atmosphere.color_start = { fog.color[0], fog.color[1], fog.color[2], fog.start };
        result.atmosphere.inverse_range_and_padding[0] = 1.f / ( fog.end - fog.start );
    }
    constexpr float far_sun_radius = iris_shadow_radius;
    if( enable_sun_shadow && ( scene.origin.z() >= 0 || scene.sky.visible ) &&
        scene.sky.sun_y >= .12f && daylight >= .1f ) {
        const std::array<float, 3> sun{ scene.sky.sun_x, scene.sky.sun_y, scene.sky.sun_z };
        const std::array<double, 3> anchor{ static_cast<double>( scene.origin.x() ),
                                            static_cast<double>( scene.origin.z() ) * fp3d_camera::floor_height,
                                            static_cast<double>( scene.origin.y() ) };
        auto &uniforms = result.atmosphere;
        uniforms.sun_clip_from_world = fp3d_gpu_camera_math::sun_shadow_clip_from_world(
                                          sun, anchor, 28.f, fp3d_gpu::sun_shadow_size );
        uniforms.far_sun_clip_from_world = fp3d_gpu_camera_math::sun_shadow_clip_from_world(
                                              sun, anchor, far_sun_radius,
                                              fp3d_gpu::far_sun_shadow_size );
        result.single_sun_clip_from_world = fp3d_gpu_camera_math::sun_shadow_clip_from_world(
                                          sun, basic_native_lighting ? fp3d_gpu_camera_math::native_shadow_anchor( anchor ) : anchor,
                                          38.f, fp3d_gpu::sun_shadow_size );
        if( basic_native_lighting ) {
            uniforms.far_sun_clip_from_world = result.single_sun_clip_from_world;
        }
        uniforms.sun_direction_strength = { sun[0], sun[1], sun[2],
                                            .68f * daylight * ( 1.f - .6f * clouds ) };
        uniforms.sun_texel_sizes = { 1.f / fp3d_gpu::sun_shadow_size,
                                     1.f / fp3d_gpu::far_sun_shadow_size, 0, 0 };
    }
    if( enable_local_lights ) {
        static_assert( fp3d_gpu::max_local_lights == fp3d_local_lights::max_active );
        const auto lights = fp3d_local_lights::select( scene, pose.eye );
        auto &uniforms = result.atmosphere;
        uniforms.eye_and_light_count[3] = static_cast<float>( lights.size() );
        // The projection's last row gives the distance along the camera's forward axis.
        uniforms.forward_and_daylight = { camera->elements[12], camera->elements[13],
                                          camera->elements[14], daylight };
        for( size_t i = 0; i < lights.size(); ++i ) {
            uniforms.local_position[i] = lights[i].position;
            uniforms.local_energy[i] = lights[i].color;
            uniforms.local_beam_flags[i / 4][i % 4] = lights[i].beam;
            if( enable_local_shadows && lights[i].held_beam && uniforms.beam_index_and_texel[0] == 0 ) {
                const auto &position = lights[i].position;
                fp3d_gpu_camera_math::camera beam_view = view;
                beam_view.eye_east = position[0];
                beam_view.eye_height = position[1];
                beam_view.eye_south = position[2];
                beam_view.aspect = 1;
                // Match the legacy frustum with a half-width of 1.108 times its near plane.
                beam_view.horizontal_fov_degrees = 2.f * std::atan( 1.108f ) * 57.2957795f;
                beam_view.near_clip = .05f;
                beam_view.far_clip = position[3];
                if( const auto beam_camera = fp3d_gpu_camera_math::clip_from_world( beam_view ) ) {
                    uniforms.beam_clip_from_world = *beam_camera;
                    uniforms.beam_index_and_texel = { static_cast<float>( i + 1 ),
                                                      1.f / fp3d_gpu::beam_shadow_size, 0, 0 };
                }
            }
            if( enable_local_shadows && lights[i].fixture && lights[i].position[3] > .1f &&
                uniforms.point_index_and_texel[0] == 0 ) {
                result.point_faces = fp3d_gpu_camera_math::point_shadow_faces( lights[i].position );
                uniforms.point_index_and_texel = { static_cast<float>( i + 1 ),
                                                   1.f / fp3d_gpu::point_shadow_face_size, 0, 0 };
            }
        }
    }
    using instance_group = terrain_index::instance_group;
    terrain_index::instance_group_map temporary_groups;
    auto &groups = cache ? cache->begin_model_groups() : temporary_groups;
    terrain_index::instance_group_map cutaway_occluders;
    terrain_index::instance_group_map camera_hidden_casters;
    std::vector<instance_group *> hidden_model_bindings;
    bool gather_shadow_only = false;
    // Ordinary floors vary only by thickness and reflective surface.
    constexpr size_t surface_count = static_cast<size_t>( reflective_surface::concrete ) + 1;
    constexpr size_t floor_variants = surface_count * 2;
    std::array<instance_group *, floor_variants> floor_groups{};
    std::array<instance_group *, 2> wall_groups{};
    // Plain floors and full-height walls vary by material, geometry and the
    // two Iris shading flags. Reuse the canonical ordered group for each one.
    struct plain_iris_recipe {
        int material = -1;
        std::optional<bool> solid;
        std::array<std::array<instance_group *, 4>, floor_variants + 2> groups{};
    };
    std::unordered_map<std::string_view, plain_iris_recipe> plain_iris_materials;
    std::unordered_map<const terrain_index::wall_floor_art *, plain_iris_recipe> plain_iris_supports;
    const terrain_index::wall_floor_art *dirt_wall_floor = nullptr;
    const bool has_material_atlas = fp3d_materials::ready();
    const std::size_t atlas_slots = fp3d_materials::atlas_slot_count();
    const auto group_for = [&]( instance_group *&entry, const model_key &model ) {
        if( !entry ) {
            entry = &groups[model];
        }
        return entry;
    };
    const auto floor_variant = []( const model_key &model ) {
        return static_cast<size_t>( model.surface ) * 2 + ( model.building_height == -.26f );
    };
    const auto floor_group = [&]( const model_key &model ) {
        // Iris assigns the material before selecting the group in add_instance.
        if( iris_materials ) {
            return static_cast<instance_group *>( nullptr );
        }
        return group_for( floor_groups[floor_variant( model )], model );
    };
    terrain_index temporary_index( false );
    auto &terrain = cache ? *cache : temporary_index;
    timing.stage( "gpu_prepare_spatial_index" );
    if( terrain.ensure( scene, include_landscape ) ) {
        timing.stage( "gpu_prepare_background_terrain_ready" );
    }
    if( cache && include_landscape ) {
        terrain.prepare_wall_floors( result.material_revision, atlas_slots, has_material_atlas );
    }
    timing.stage( "gpu_prepare_terrain_gather" );
    static const bool qa_no_orientation_cache =
        std::getenv( "CDDA_FP3D_QA_NO_ORIENTATION_CACHE" ) != nullptr;
    const auto known_cell = [&]( const tripoint_abs_ms &position ) {
        const auto *tile = terrain.cells.get( position );
        return tile && overhead && fp3d_snapshot::hidden_by_cutaway( scene, *tile ) ? nullptr : tile;
    };
    const std::array<tripoint_rel_ms, 4> wall_floor_directions{ tripoint_rel_ms::north,
        tripoint_rel_ms::east, tripoint_rel_ms::south, tripoint_rel_ms::west
    };
    const auto wall_floor_for_cell = [&]( const fp3d_snapshot::cell &wall )
    -> const terrain_index::wall_floor_art & {
        static const terrain_index::wall_floor_art rejected;
        if( !dirt_wall_floor ) {
            dirt_wall_floor = terrain.wall_floor_for_material( "t_dirt" );
        }
        if( has_material_atlas ) {
            auto &wall_floor_cells = terrain.wall_floor_cells;
            if( wall_floor_cells.empty() ) {
                wall_floor_cells.resize( scene.cells.size() );
            }
            const bool use_cached_choice = !overhead || !scene.camera_cutaway ||
                                           wall.position.z() <= scene.origin.z();
            auto *&choice = wall_floor_cells[&wall - scene.cells.data()];
            if( use_cached_choice && choice ) {
                return *choice;
            }
            auto *selected = dirt_wall_floor;
            for( const auto &dir : wall_floor_directions ) {
                const auto *floor = known_cell( wall.position + dir );
                if( !floor || floor->kind != kind::floor ) {
                    continue;
                }
                const size_t ordinal = floor - scene.cells.data();
                auto *&art = wall_floor_cells[ordinal];
                if( !art ) {
                    art = &rejected;
                    if( terrain.plain_cells[ordinal] || can_supply_wall_floor( *floor, false ) ) {
                        const auto *candidate = terrain.wall_floor_for_material( wall_floor_material_key( *floor ) );
                        if( candidate && candidate->opaque ) {
                            art = candidate;
                        }
                    }
                }
                if( art != &rejected ) {
                    selected = art;
                    break;
                }
            }
            if( use_cached_choice ) {
                choice = selected;
            }
            return *selected;
        }
        return *dirt_wall_floor;
    };
    const auto monster_walls = overhead ? fp3d_scene::monster_cutaway_walls( scene, pose.eye, known_cell ) :
                               std::unordered_set<tripoint_abs_ms>{};
    // A shortened wall exposes its neighbours' side faces. Keep just this
    // seam live so moving an actor cannot bake an opening into a shared page.
    std::unordered_set<tripoint_abs_ms> live_wall_edges;
    const auto mark_wall_edges = [&]( const tripoint_abs_ms &p ) {
        live_wall_edges.insert( p );
        for( const auto &dir : wall_floor_directions ) {
            live_wall_edges.insert( p + dir );
        }
    };
    for( const auto &p : monster_walls ) {
        mark_wall_edges( p );
    }
    if( overhead && scene.pointer_room ) {
        for( const auto &p : scene.pointer_room->columns ) {
            if( const auto *tile = terrain.cells.get( p ); tile && tile->kind == kind::wall ) {
                mark_wall_edges( p );
            }
        }
    }
    const auto may_lower_wall = [&]( const fp3d_snapshot::cell &tile ) {
        return overhead && ( monster_walls.count( tile.position ) ||
                             ( scene.pointer_room && tile.position.z() == scene.origin.z() &&
                               fp3d_snapshot::cutaway_column( scene, tile ) ) );
    };
    const auto live_wall_seam = [&]( const tripoint_abs_ms &p ) {
        if( !overhead ) {
            return false;
        }
        if( !live_wall_edges.empty() && live_wall_edges.count( p ) ) {
            return true;
        }
        if( !scene.camera_cutaway || p.z() <= scene.origin.z() ) {
            return false;
        }
        // A wall can border a cut even when its own column stays intact.
        for( const auto &dir : wall_floor_directions ) {
            const auto *other = terrain.cells.get( p + dir );
            if( other && fp3d_snapshot::hidden_by_cutaway( scene, *other ) ) {
                return true;
            }
        }
        return false;
    };
    const auto &vehicle_roofs = terrain.vehicle_roofs;
    // A full-width wall and the side of the slab above are coplanar.
    // Give the entire shared band to the solid slab. Do not shorten the
    // wall to a cutaway, grille, water shader or material with alpha holes.
    std::unordered_map<std::string_view, bool> slab_types;
    const auto wall_slab_offset = [&]( const fp3d_snapshot::cell *above ) {
        if( !include_landscape || !above || above->kind != kind::floor || above->water ||
            fp3d_scene::water_surface_offset( *above ) != 0.f ||
            !can_cache_terrain( *above, false, slab_types ) ||
            vehicle_roofs.floors.count( above->position ) ) {
            return 0.f;
        }
        const auto texel = fp3d_materials::lookup_gpu( fp3d_materials::terrain_key( *above ) );
        if( texel && !fp3d_materials::gpu_rect_is_opaque( *texel ) ) {
            return 0.f;
        }
        const auto mask = terrain.shore.shore_in( terrain_index::shore_cache::block_of( above->position ) );
        return ( mask & terrain_index::shore_cache::cell_bit( above->position ) ) ? -.26f : -.08f;
    };
    const auto open_wall_height_offset = [&]( const fp3d_snapshot::cell &above ) {
        const float water = fp3d_scene::water_surface_offset( above );
        return water == 0.f ? wall_slab_offset( &above ) : water;
    };
    const std::optional<fp3d_materials::uv_rect> unit_uv = fp3d_materials::uv_rect{ 0, 0, 1, 1 };
    const auto solid_texel = iris_opaque || ( overhead && scene.camera_cutaway ) ?
                             fp3d_materials::lookup_gpu( fp3d_materials::solid_white_texture ) : std::nullopt;
    const auto set_solid_texel = [&]( fp3d_gpu::mesh_instance &instance ) {
        if( solid_texel ) {
            instance.uv_rect = { solid_texel->left, solid_texel->top, solid_texel->right, solid_texel->bottom };
        }
    };
    const auto add_cutaway_occluder = [&]( const model_key &model, const tripoint_rel_ms &rel, float height ) {
        fp3d_gpu::mesh_instance instance;
        instance.offset = { static_cast<float>( rel.x() ), height, static_cast<float>( rel.y() ), 1.f };
        set_solid_texel( instance );
        cutaway_occluders[model].push_back( instance );
    };
    using furniture_kind = fp3d_furniture::kind;
    const auto glass_texel = use_iris_glass ?
                             fp3d_materials::lookup_gpu( fp3d_materials::iris_glass_texture ) : std::nullopt;
    const auto water_bed_texel = iris_water_materials ?
                                 fp3d_materials::lookup_gpu( fp3d_materials::iris_water_bed_texture ) :
                                 std::nullopt;
    const auto glass_id = [&]( const std::string &id ) -> std::optional<int> {
        if( clear_glass ) {
            return glass_texel ? clear_glass_id : std::nullopt;
        }
        // A pack with no explicit ID can still shade a default translucent block.
        return glass_texel ? std::optional( fp3d_iris::glass_material_id(
                                               *iris_water_materials, id ).value_or( -1 ) ) : std::nullopt;
    };
    const auto set_glass_texel = [&]( fp3d_gpu::mesh_instance &instance ) {
        const float u = ( glass_texel->left + glass_texel->right ) / 2;
        const float v = ( glass_texel->top + glass_texel->bottom ) / 2;
        instance.uv_rect = { u, v, u, v };
    };
    std::vector<sorted_pane> panes;
    std::vector<batch> translucent_models;
    struct sorted_blend {
        float depth;
        batch draw;
        // The completed panes array stays fixed through both sorting paths.
        const fp3d_gpu::mesh_instance *deferred_pane = nullptr;
    };
    std::vector<sorted_blend> sorted_blends;
    bool fading_open_panes = false;
    const auto blend_depth = [&]( const fp3d_gpu::mesh_instance &instance, float height ) {
        return result.camera.transform( instance.offset[0], instance.offset[1] + height,
                                        instance.offset[2] )[3];
    };
    std::vector<batch> blueprint_models;
    std::vector<fp3d_gpu::mesh_instance> ground_layers;
    struct iris_ground_layer {
        fp3d_gpu::mesh_instance instance;
        int material;
        bool overhead_occluded;
    };
    std::vector<iris_ground_layer> iris_ground_layers;
    const fp3d_camera::frustum world_view( pose.yaw, pose.pitch, view.aspect, view.far_clip );
    static const bool compare_sun_casters = SDL_getenv( "CDDA_FP3D_PLAYER_QA_FULL_SUN_CASTERS" ) ||
                                            SDL_getenv( "CDDA_FP3D_PLAYER_QA_NATIVE_SUN" );
    using culling = fp3d_iris::shadow_culling;
    const auto shadow_mode = pack_shadow ? pack_shadow->mode : culling::automatic;
    const auto toward_light = pack_shadow ? iris_shadow_direction( result.iris_sun ) : result.iris_sun;
    // Match the pack's snapped day/night projection independently of the
    // optional native sunlight pass. Distance limits do not scale the map.
    const auto shadow_clip = pack_shadow ? fp3d_gpu_camera_math::sun_shadow_clip_from_world(
                                 toward_light, result.iris_shadow_anchor, iris_shadow_radius, pack_shadow->resolution ) :
                             result.atmosphere.far_sun_clip_from_world;
    const bool clip_player_sun_casters = !compare_sun_casters && shadow_mode != culling::disabled &&
                                         ( shadow_mode != culling::automatic ||
                                           ( replace_avatar && !sort_avatar_transparency && iris_opaque &&
                                             iris_shadow_materials && !basic_native_lighting ) );
    // Landscape extends from ground level. Leave a storey below the scene
    // for geometry such as submerged beds and slab undersides.
    const float receiver_floor = ( std::min( scene.min_z, 0 ) - scene.origin.z() - 1 ) *
                                 fp3d_camera::floor_height - pose.eye.height;
    const auto sun_shadow_can_reach_view = [&]( float x, float y, float z, float radius ) {
        // Leave room for the pack's receiver bias and soft edge.
        return !clip_player_sun_casters || world_view.intersects_shadow( x - pose.eye.x,
               y - pose.eye.height, z - pose.eye.y, radius + 1.f, toward_light,
               receiver_floor );
    };
    const auto in_sun_range = [&]( float x, float y, float z, float radius ) {
        const auto &lighting = result.atmosphere;
        if( pack_shadow ) {
            // Voxel writes are player-centred and may still be needed at
            // night or behind a displaced third-person camera.
            const float px = x - avatar_offset.x;
            const float pz = z - avatar_offset.y;
            if( pack_shadow->protects( px * px + y * y + pz * pz, radius ) ) {
                return true;
            }
            const float dx = x - pose.eye.x;
            const float dy = y - pose.eye.height;
            const float dz = z - pose.eye.y;
            if( !compare_sun_casters && pack_shadow->beyond( dx * dx + dy * dy + dz * dz, radius ) ) {
                return false;
            }
            if( shadow_mode == culling::disabled ) {
                return true;
            }
        }
        if( !pack_shadow && lighting.sun_direction_strength[3] <= 0 ) {
            return false;
        }
        const auto sun = shadow_clip.transform( x, y, z );
        const float edge = 1.f + radius / ( basic_native_lighting ? 38.f : far_sun_radius );
        return std::abs( sun[0] ) <= edge && std::abs( sun[1] ) <= edge &&
               sun_shadow_can_reach_view( x, y, z, radius );
    };
    const auto in_shadow_range = [&]( float x, float y, float z, float radius ) {
        const auto &lighting = result.atmosphere;
        if( in_sun_range( x, y, z, radius ) ) {
            return true;
        }
        for( const float index : { lighting.beam_index_and_texel[0], lighting.point_index_and_texel[0] } ) {
            if( index > 0 ) {
                const auto &source = lighting.local_position[static_cast<size_t>( index ) - 1];
                const float dx = x - source[0];
                const float dy = y - source[1];
                const float dz = z - source[2];
                const float range = radius + source[3];
                if( dx * dx + dy * dy + dz * dz <= range * range ) {
                    return true;
                }
            }
        }
        return false;
    };
    const bool allow_wall_faces = cache && cache->reduce_wall_faces &&
                                  ( basic_native_lighting || ( verified_iris_camera_coverage && iris_materials ) );
    // Camera-dependent variants must never affect the shadow map. Shared
    // interior faces can still be omitted while shadow passes are active.
    const bool allow_wall_directions = allow_wall_faces && basic_native_lighting && !iris_shadow_materials &&
                                       result.atmosphere.sun_direction_strength[3] <= 0.f &&
                                       result.atmosphere.beam_index_and_texel[0] <= 0.f &&
                                       result.atmosphere.point_index_and_texel[0] <= 0.f;
    const auto camera_wall_mask = [&]( const model_key &model, const fp3d_gpu::mesh_instance &instance ) {
        unsigned mask = model.wall_hidden_sides;
        if( allow_wall_directions && model.wall_camera_safe && pose.eye.height >= instance.offset[1] + .1f ) {
            const float east = pose.eye.x - instance.offset[0];
            const float south = pose.eye.y - instance.offset[2];
            // Leave the full mesh near the camera plane or inside the block.
            constexpr float margin = fp3d_scene::wall_width * .5f + .12f;
            if( east < -margin ) {
                mask |= 2;
            } else if( east > margin ) {
                mask |= 8;
            }
            if( south < -margin ) {
                mask |= 4;
            } else if( south > margin ) {
                mask |= 1;
            }
        }
        return mask;
    };
    // Resolve the current pass after applying the page's world-space shift.
    // A cache hit and a newly built instance must use identical wall masks
    // and shadow routing, regardless of which camera populated the page.
    const auto submit_terrain = [&]( const model_key &model, const fp3d_gpu::mesh_instance &instance,
                                     instance_group *destination, std::optional<std::uint32_t> id ) {
        if( gather_shadow_only ) {
            if( !id ) {
                camera_hidden_casters[model].push_back( instance );
                return;
            }
            if( hidden_model_bindings.size() <= *id ) {
                hidden_model_bindings.resize( terrain.static_draw_models.size(), nullptr );
            }
            auto *&binding = hidden_model_bindings[*id];
            if( !binding ) {
                binding = &camera_hidden_casters[model];
            }
            binding->push_back( instance );
            return;
        }
        if( allow_wall_directions && model.wall_camera_safe ) {
            const auto mask = camera_wall_mask( model, instance );
            if( mask != model.wall_hidden_sides ) {
                auto facing = model;
                facing.wall_hidden_sides = mask;
                ++result.wall_camera_trimmed_instances;
                groups[facing].push_back( instance );
                return;
            }
        }
        if( id ) {
            destination = group_for( terrain.static_draw_bindings[*id], model );
        }
        ( destination ? *destination : groups[model] ).push_back( instance );
    };
    std::unordered_map<const fp3d_snapshot::cell *, bool> wall_joinable;
    const auto joinable_wall = [&]( const fp3d_snapshot::cell &other ) {
        if( const auto it = wall_joinable.find( &other ); it != wall_joinable.end() ) {
            return it->second;
        }
        bool result = false;
        if( other.kind == kind::wall && !other.water && !may_lower_wall( other ) &&
            other.known == fp3d_snapshot::knowledge::visible &&
            !terrain.plain_cells.empty() && terrain.plain_cells[&other - scene.cells.data()] &&
            ( basic_native_lighting || photon_coverage_tile( other ) ) &&
            !fp3d_scene::upper_floor_owns_cap( terrain.cells.get( other.position + tripoint_rel_ms::above ) ) ) {
            const auto uv = fp3d_materials::lookup_gpu( fp3d_materials::terrain_key( other ) );
            result = !uv || fp3d_materials::gpu_rect_is_opaque( *uv );
        }
        wall_joinable.emplace( &other, result );
        return result;
    };
    const auto add_pane = [&]( pane_shape type, const tripoint_rel_ms &rel, float height,
                               const std::optional<fp3d_materials::uv_rect> &uv, float tint,
                               float opacity, const std::array<float, 4> *preview_color,
                                std::optional<int> iris_material, bool clear_pane ) {
        fp3d_gpu::mesh_instance instance;
        instance.offset = { static_cast<float>( rel.x() ), height, static_cast<float>( rel.y() ),
                            uv && !iris_material ? fp3d_gpu::unlit_cutout( .01f ) : 2.f };
        if( iris_material ) {
            // Tileset artwork can contain an opaque frame or baked reflections.
            // The real geometry supplies the frame and the atlas supplies transmission.
            set_glass_texel( instance );
        } else if( uv ) {
            instance.uv_rect = { uv->left, uv->top, uv->right, uv->bottom };
        }
        instance.tint = !clear_pane && !iris_material && type != pane_shape::window &&
                        type != pane_shape::turned_window ?
                        std::array<float, 4>{ tint * .66f, tint * .89f, tint, opacity } :
                        std::array<float, 4>{ tint, tint, tint, opacity };
        if( preview_color ) {
            instance.tint = *preview_color;
        }
        const float dx = rel.x() - pose.eye.x;
        const float dy = height - pose.eye.height + ( type == pane_shape::skylight ? 0.f : 1.5f );
        const float dz = rel.y() - pose.eye.y;
        panes.push_back( { type, dx * dx + dy * dy + dz * dz, instance, iris_material, clear_pane } );
    };
    bool prepared_blueprint = false;
    std::optional<fp3d_targeting::edge_outline> pickup_outline;
    const std::array<float, 4> preview_color = blueprint && blueprint->valid ?
            std::array<float, 4>{ .15f, .9f, .3f, .35f } :
            std::array<float, 4>{ .95f, .15f, .3f, .35f };
    const auto metal_deck = []( const std::string &id ) {
        return id == "t_metal_floor_no_roof" || id == "t_floor_metal_gangway";
    };
    const model_key shadow_slab{ shape::floor, 0.f, 0.f, -.08f };
    const auto tile_in_view = [&]( float vegetation_height, const tripoint_rel_ms &rel ) {
        const float center = rel.z() * fp3d_camera::floor_height + fp3d_camera::floor_height * .5f;
        const float radius = std::max( fp3d_terrain_worker::minimum_cell_radius,
                                       vegetation_height + .5f );
        return world_view.contains( rel.x() - pose.eye.x, center - pose.eye.height,
                                    rel.y() - pose.eye.y, radius ) ||
               in_shadow_range( rel.x(), center, rel.y(), radius );
    };
    terrain_index::static_draw_page *record_static = nullptr;
    bool invalid_static_route = false;
    const auto terrain_tint = []( bool memory, int level ) {
        return memory ? ( level < 0 ? .60f : occluded_terrain_tint ) : visible_terrain_tint;
    };
    const auto plain_floor_tint = [&]( bool memory, int level, bool missing ) -> std::array<float, 4> {
        if( missing && !memory ) {
            return { .32f, .36f, .28f, 1.f };
        }
        const float tint = terrain_tint( memory, level );
        const float value = missing ? tint * .57f : tint;
        return { value, value, value, 1.f };
    };
    const auto moving_fixture = [&]( const tripoint_abs_ms &pos ) -> const realtime::furniture_offset * {
        for( const auto &drag : scene.dragged_furniture ) {
            if( drag.tile == pos ) {
                return &drag;
            }
        }
        return nullptr;
    };
    const auto gather_tile = [&]( const fp3d_snapshot::cell &tile, bool preview,
                                  const terrain_index::chunk *chunk, bool plain_terrain,
                                  bool fully_in_view ) {
        const auto rel = tile.position - scene.origin;
        if( !include_landscape && ( std::abs( rel.x() ) > 24 || std::abs( rel.y() ) > 24 ||
                                    tile.terrain == "t_radio_tower" ) ) {
            return;
        }
        const bool memory = tile.known == fp3d_snapshot::knowledge::remembered;
        const float tint = terrain_tint( memory, rel.z() );
        const float storey = rel.z() * fp3d_camera::floor_height + ( preview ? .025f : 0.f );
        if( include_landscape && !fully_in_view && !preview && !tile_in_view( tile.vegetation_height, rel ) ) {
            return;
        }
        if( !preview && overhead && fp3d_snapshot::hidden_by_cutaway( scene, tile ) ) {
            if( tile.is_ramp ) {
                const auto physical_cell = [&]( const tripoint_abs_ms &position ) {
                    return terrain.cells.get( position );
                };
                if( !fp3d_ramp::covered( tile, physical_cell( tile.position + tripoint_rel_ms::above ) ) ) {
                    const auto plane = fp3d_ramp::plane( tile, physical_cell );
                    add_cutaway_occluder( { shape::ramp, plane.dx, plane.dy }, rel, storey + plane.center );
                }
            } else if( tile.floor_present && !tile.open_air && !tile.goes_down &&
                       !fp3d_snapshot::is_glass_roof( tile.terrain ) &&
                       fp3d_scene::water_surface_offset( tile ) >= 0 && tile.terrain != "t_radio_tower" ) {
                add_cutaway_occluder( shadow_slab, rel, storey );
            }
            if( tile.kind == kind::wall && tile.vegetation.empty() ) {
                add_cutaway_occluder( { shape::capped_wall }, rel, storey );
            }
            return;
        }
        // Most plain ground tiles do not need an upper-cell lookup.
        std::optional<const fp3d_snapshot::cell *> above_cell;
        const auto physical_above = [&]() {
            if( !above_cell ) {
                above_cell = terrain.cells.get( tile.position + tripoint_rel_ms::above );
            }
            return *above_cell;
        };
        const bool lifted_ceiling = !preview && overhead && scene.camera_cutaway &&
                                    rel.z() == 0 && fp3d_snapshot::cutaway_column( scene, tile );
        if( lifted_ceiling && !tile.glass_ceiling &&
            ( tile.ceiling_present || tile.cutaway_ceiling ) && !physical_above() ) {
            // A lower cell can retain an opaque ceiling even when its upper
            // surface is outside the captured geometry.
            add_cutaway_occluder( shadow_slab, rel, storey + fp3d_camera::floor_height );
        }
        const auto near_room_wall = [&]() {
            if( !preview && monster_walls.count( tile.position ) ) {
                return true;
            }
            if( preview || !overhead || !scene.pointer_room || !fp3d_snapshot::cutaway_column( scene, tile ) ||
                tile.position.z() != scene.origin.z() || tile.kind != kind::wall ) {
                return false;
            }
            int neighbours = 0;
            bool near = false;
            for( const auto &dir : { tripoint_rel_ms::north, tripoint_rel_ms::east,
                     tripoint_rel_ms::south, tripoint_rel_ms::west } ) {
                if( scene.pointer_room->interior.count( tile.position + dir ) ) {
                    ++neighbours;
                    near |= dir.x() * ( pose.eye.x - rel.x() ) +
                            dir.y() * ( pose.eye.y - rel.y() ) < 0;
                }
            }
            // Keep pillars and partitions inside the selected region full height.
            return neighbours == 1 && near;
        };
        const bool lower_wall = tile.kind == kind::wall && near_room_wall();
        if( lower_wall && tile.vegetation.empty() && !fp3d_furniture::world_prop( tile.terrain ) ) {
            add_cutaway_occluder( { shape::capped_wall, -fp3d_scene::cutaway_wall_height }, rel,
                                  storey + fp3d_scene::cutaway_wall_height );
        }
        reflective_surface wet_surface = reflective_surface::none;
        plain_iris_recipe *plain_iris = nullptr;
        const fp3d_snapshot::cell *window_wall = nullptr;
        const auto add_instance = [&]( model_key model, const std::optional<fp3d_materials::uv_rect> &uv,
                                       float height, std::optional<std::array<float, 4>> color = {},
                                       bool unlit = false, instance_group *destination = nullptr,
                                       float cutout = 0.f, std::string_view material_id = {},
                                       std::optional<bool> cached_opacity = {} ) {
            fp3d_gpu::mesh_instance instance;
            instance.offset = { static_cast<float>( rel.x() ), height,
                                static_cast<float>( rel.y() ), unlit ? ( uv ? -2.f : 2.f ) :
                                ( uv ? -cutout : 1.f ) };
            if( !preview && model.type == shape::furniture &&
                tile.known == fp3d_snapshot::knowledge::visible ) {
                if( const auto *drag = moving_fixture( tile.position ) ) {
                    instance.offset[0] += drag->shift[0];
                    instance.offset[2] += drag->shift[1];
                }
            }
            if( uv ) {
                instance.uv_rect = { uv->left, uv->top, uv->right, uv->bottom };
            } else if( model.iris_glass_material ) {
                set_glass_texel( instance );
            }
            instance.tint = color.value_or( std::array<float, 4>{ tint, tint, tint, 1 } );
            if( model.native_transparent_water ) {
                const bool deep = tile.water ? tile.water->depth == fp3d_snapshot::water_depth::deep :
                                  tile.terrain.find( "_dp" ) != std::string::npos;
                instance.tint[3] = deep ? .78f : .50f;
                instance.offset[3] = uv ? fp3d_gpu::lit_texture_without_cutout :
                                     fp3d_gpu::faded_solid_material;
            }
            const bool selected_container = !preview && pickup && pickup->type == pickup_kind::furniture &&
                                            pickup->tile == tile.position && model.type == shape::furniture;
            if( selected_container ) {
                instance.offset[3] = uv ? fp3d_gpu::pickup_texture_material : fp3d_gpu::pickup_model_material;
            }
            model.open_structure = overhead && tile.open_structure_above && !preview;
            if( preview ) {
                model.blueprint = true;
                model.surface = reflective_surface::none;
                instance.offset[3] = uv ? fp3d_gpu::unlit_cutout( .01f ) : 2.f;
                instance.tint = preview_color;
                prepared_blueprint = true;
            }
            const bool window = model.type == shape::window;
            const bool furniture = model.type == shape::furniture || model.type == shape::furniture_light_head;
            const bool opaque = model.type != shape::water && !translucent_model( model );
            if( iris_materials && !preview && opaque && !model.iris_terrain_material &&
                instance.tint[3] == 1.f && !selected_container &&
                !( model.type == shape::furniture_light_head && unlit ) ) {
                if( plain_iris && material_id.empty() ) {
                    model.iris_terrain_material = plain_iris->material;
                } else {
                    auto material = !material_id.empty() || furniture ||
                                    ( window && !window_wall ) ? fp3d_iris::virtual_material{} :
                                    fp3d_iris::terrain_material( window ? *window_wall : tile );
                    if( !material_id.empty() ) {
                        material.native_id = "cdda:";
                        material.native_id += material_id;
                        if( model.shore == model_key::shore_geometry::iris_bed ) {
                            material.shader_id = "minecraft:dirt";
                        }
                    } else if( furniture ) {
                        material.native_id = "cdda:" + model.furniture_id;
                    } else if( window && !window_wall ) {
                        material.native_id = std::string( "cdda:" ) + fp3d_scene::default_window_surround( tile );
                    }
                    // The frame and supporting solids are separate from the glass pane or water surface.
                    if( material.surface != fp3d_iris::material_surface::solid ) {
                        material.shader_id.clear();
                    }
                    model.iris_terrain_material = iris_materials->resolve( material ).value_or( -1 );
                }
                model.iris_terrain_solid = plain_iris && material_id.empty() && plain_iris->solid ?
                                           *plain_iris->solid : cached_opacity ? *cached_opacity :
                                           !uv || fp3d_materials::gpu_rect_is_opaque( *uv );
            }
            if( model.iris_terrain_material ) {
                if( model.type == shape::plant || model.type == shape::grass ) {
                    const auto *above = physical_above();
                    const bool canopy = above && above->terrain.compare( 0, 9, "t_treetop" ) == 0;
                    const bool opaque_roof = !canopy && ( tile.ceiling_present || tile.cutaway_ceiling ||
                                             ( above && above->floor_present && !above->open_air ) );
                    model.iris_plant_exposed = tile.position.z() >= 0 && !opaque_roof &&
                                               !tile.glass_ceiling && !vehicle_roofs.ceilings.count( tile.position );
                }
                if( !uv ) {
                    set_solid_texel( instance );
                }
                model.iris_overhead_occluded = scene.camera_geometry && overhead &&
                                               memory && rel.z() >= 0 && !tile.exterior_only;
                destination = nullptr;
                if( plain_iris && material_id.empty() && model.terrain_id.empty() && model.param_x == 0.f &&
                    !model.wall_camera_safe && !model.wall_hidden_sides &&
                    model.shore == model_key::shore_geometry::shared ) {
                    const size_t variant = model.type == shape::floor ? floor_variant( model ) :
                                           floor_variants + ( model.type == shape::open_wall );
                    const size_t flags = model.iris_terrain_solid + 2 * model.iris_overhead_occluded;
                    destination = group_for( plain_iris->groups[variant][flags], model );
                }
            }
            if( record_static ) {
                const bool static_shape = model.type == shape::floor || model.type == shape::capped_wall ||
                                          model.type == shape::open_wall || model.type == shape::furniture;
                if( static_shape && opaque && instance.tint[3] == 1.f &&
                    model.shore == model_key::shore_geometry::shared ) {
                    const bool dim = model.iris_overhead_occluded;
                    model.iris_overhead_occluded = false;
                    const auto record = terrain.static_draw( instance, model, wet_surface );
                    if( dim ) {
                        terrain.dimmed_model( record.dry_model );
                        model.iris_overhead_occluded = true;
                    }
                    record_static->records.push_back( record );
                } else {
                    invalid_static_route = true;
                }
            }
            submit_terrain( model, instance, destination, std::nullopt );
        };
        const auto add_wall = [&]( model_key wall, const fp3d_snapshot::cell *above,
                                    const std::optional<fp3d_materials::uv_rect> &uv,
                                    const std::optional<std::array<float, 4>> &color,
                                    instance_group *destination = nullptr ) {
            if( iris_water_materials && !preview && wall.type == shape::open_wall &&
                wall.param_x < 0.f && above && !above->exterior_only &&
                above->known == fp3d_snapshot::knowledge::visible &&
                !( overhead && tile.open_structure_above && open_structure_opacity < 1.f ) ) {
                const auto water = fp3d_iris::terrain_material( *above );
                if( water.surface == fp3d_iris::material_surface::water &&
                    iris_water_materials->resolve( water ) ) {
                    // A wall reaching the resting water plane blocks animated
                    // troughs. The shallow bed supplies its cap. A deep tile over
                    // a solid column needs its own cap below the water surface.
                    wall.shore = model_key::shore_geometry::native_wall;
                    add_instance( wall, uv, storey, color );
                    wall.shore = model_key::shore_geometry::iris_wall;
                    wall.param_x -= water.deep_water ? deep_water_depth : shallow_water_depth;
                    if( water.deep_water ) {
                        wall.type = shape::capped_wall;
                    }
                    result.has_iris_shore_geometry = true;
                    destination = nullptr;
                }
            }
            if( allow_wall_faces && plain_terrain && !preview && wall.type == shape::capped_wall &&
                wall.param_x == 0.f && !tile.water && !memory &&
                ( basic_native_lighting || photon_coverage_tile( tile ) ) &&
                ( !uv || fp3d_materials::gpu_rect_is_opaque( *uv ) ) ) {
                wall.wall_camera_safe = true;
                destination = nullptr;
                const std::array<tripoint_rel_ms, 4> directions{ tripoint_rel_ms::north,
                    tripoint_rel_ms::east, tripoint_rel_ms::south, tripoint_rel_ms::west
                };
                for( size_t i = 0; i < directions.size(); ++i ) {
                    const auto *other = known_cell( tile.position + directions[i] );
                    if( other && joinable_wall( *other ) ) {
                        wall.wall_hidden_sides |= 1u << i;
                    }
                }
            }
            add_instance( wall, uv, storey, color, false, destination );
        };
        const auto support_material = [&]( const char *ground, std::string support_id,
        const char *guardrail_ground, bool covered ) {
            if( support_id == ground ) {
                for( const auto &direction : wall_floor_directions ) {
                    const auto *neighbour = known_cell( tile.position + direction );
                    if( !neighbour || !can_supply_wall_floor( *neighbour, covered ) ) {
                        continue;
                    }
                    auto key = wall_floor_material_key( *neighbour );
                    if( const auto adjacent_uv = fp3d_materials::lookup_gpu( key );
                        adjacent_uv && fp3d_materials::gpu_rect_is_opaque( *adjacent_uv ) ) {
                        return std::make_pair( std::move( key ), adjacent_uv );
                    }
                }
            }
            auto uv = fp3d_materials::lookup_gpu( support_id );
            if( !uv && guardrail_ground ) {
                support_id = "t_pavement";
                uv = fp3d_materials::lookup_gpu( support_id );
            }
            if( !uv && support_id != ground ) {
                support_id = ground;
                uv = fp3d_materials::lookup_gpu( support_id );
            }
            return std::make_pair( std::move( support_id ), uv );
        };
        const auto support_fallback = [&]( const std::optional<fp3d_materials::uv_rect> &uv )
        -> std::optional<std::array<float, 4>> {
            if( uv ) {
                return std::nullopt;
            }
            return std::array<float, 4>{ .39f * tint, .33f * tint, .25f * tint, 1.f };
        };
        if( cache && plain_terrain ) {
            const bool floor = tile.kind == kind::floor;
            const bool slab = tile.floor_present && !vehicle_roofs.floors.count( tile.position );
            if( floor && !slab ) {
                return;
            }
            if( iris_materials && !tile.water ) {
                // can_cache_terrain excludes air, panes and legacy water IDs.
                // Loaded submerged terrain still has water traits and uses the full resolver.
                const auto [item, inserted] = plain_iris_materials.try_emplace( tile.terrain );
                plain_iris = &item->second;
                if( inserted ) {
                    plain_iris->material = iris_materials->resolve( fp3d_iris::terrain_material( tile ) ).value_or( -1 );
                }
            }
            const auto local = tile.position - chunk->anchor;
            const auto slot = local.y() * terrain_index::chunk_width + local.x();
            const auto &cached = chunk->recipes->get( slot, tile, result.material_revision, atlas_slots );
            model_key support{ shape::floor };
            support.building_height = ( chunk->shore & ( terrain_index::shore_cache::mask{1} << slot ) ) ?
                                      -.26f : -.08f;
            std::optional<std::array<float, 4>> fallback;
            if( !cached.uv ) {
                ++result.missing;
                if( floor ) {
                    fallback = plain_floor_tint( memory, rel.z(), true );
                } else if( !memory ) {
                    fallback = std::array<float, 4>{ .58f, .60f, .64f, 1.f };
                }
            }
            if( floor ) {
                if( ( record_static || ( !memory && wet_pavement ) ) &&
                    cached.surface != reflective_surface::none ) {
                    const auto *above = known_cell( tile.position + tripoint_rel_ms::above );
                    if( !above || !above->floor_present || above->open_air ) {
                        wet_surface = cached.surface;
                        if( !memory && wet_pavement ) {
                            support.surface = wet_surface;
                        }
                    }
                }
                if( fp3d_stone::ground( tile.terrain ) ) {
                    support.terrain_id = tile.terrain;
                }
                add_instance( support, cached.uv, storey, fallback, false,
                              support.terrain_id.empty() ? floor_group( support ) : nullptr, 0.f, {},
                              cached.opaque );
                ++result.floor_count;
            } else {
                if( slab ) {
                    const auto &art = wall_floor_for_cell( tile );
                    auto *wall_material = plain_iris;
                    if( iris_materials ) {
                        const auto [it, inserted] = plain_iris_supports.try_emplace( &art );
                        plain_iris = &it->second;
                        if( inserted ) {
                            fp3d_iris::virtual_material material;
                            material.native_id = "cdda:";
                            material.native_id += art.material;
                            plain_iris->material = iris_materials->resolve( material ).value_or( -1 );
                            plain_iris->solid = !art.uv || art.opaque;
                        }
                    }
                    add_instance( support, art.uv, storey, support_fallback( art.uv ), false, floor_group( support ) );
                    plain_iris = wall_material;
                }
                model_key wall{ shape::capped_wall };
                if( fp3d_stone::wall( tile.terrain ) ) {
                    wall.terrain_id = tile.terrain;
                }
                const auto *above = known_cell( tile.position + tripoint_rel_ms::above );
                if( fp3d_scene::upper_floor_owns_cap( above ) ) {
                    wall.type = shape::open_wall;
                    wall.param_x = open_wall_height_offset( *above );
                    ++result.uncapped_walls;
                }
                if( lower_wall ) {
                    wall.type = shape::capped_wall;
                    wall.param_x = fp3d_scene::cutaway_wall_height - fp3d_camera::floor_height;
                }
                // A wall under water can have a distinct top height.
                auto *destination = !iris_materials && wall.param_x == 0.f && wall.terrain_id.empty() ?
                                    group_for( wall_groups[wall.type == shape::open_wall], wall ) : nullptr;
                add_wall( wall, above, cached.uv, fallback, destination );
                ++result.wall_count;
            }
            return;
        }
        const float water_height = fp3d_scene::water_surface_offset( tile );
        const auto tile_pane = [&]( pane_shape type, float height,
                                    const std::optional<fp3d_materials::uv_rect> &uv, float opacity = .32f,
                                    bool glass = true ) {
            const bool clear_pane = glass && clear_glass && !preview;
            if( clear_pane ) {
                opacity = clear_glass_opacity;
            }
            if( overhead && tile.open_structure_above && !preview ) {
                opacity *= open_structure_opacity;
                fading_open_panes |= open_structure_opacity < 1.f;
            }
            const auto material = glass && !preview ? glass_id( tile.terrain ) : std::nullopt;
            add_pane( type, rel, height, clear_pane ? std::nullopt : uv, tint, opacity,
                      preview ? &preview_color : nullptr, material, clear_pane );
            if( material && !clear_pane ) {
                if( const auto color = fp3d_iris::stained_glass_tint( tile.terrain ) ) {
                    for( size_t axis = 0; axis < color->size(); ++axis ) {
                        panes.back().instance.tint[axis] *= ( *color )[axis];
                    }
                }
            }
            prepared_blueprint |= preview;
        };
        const std::array<float, 4> clear_glass_color{ tint, tint, tint, clear_glass_opacity };
        const auto add_glass_shards = [&]( model_key model ) {
            model.type = shape::glass_shards;
            model.clear_glass = clear_glass && !preview;
            if( model.clear_glass ) {
                add_instance( model, std::nullopt, storey, clear_glass_color, true );
            } else {
                add_instance( model, std::nullopt, storey );
            }
        };
        if( tile.terrain == "t_radio_tower" ) {
            add_instance( { shape::radio_tower }, std::nullopt, storey );
            return;
        }
        if( !tile.vegetation.empty() ) {
            if( const auto uv = fp3d_materials::lookup_gpu( "$plant:" + tile.vegetation ) ) {
                const shape plant_type = ( tile.vegetation == "f_lilypad" ||
                                           ( !fp3d_models::undead() && tile.vegetation == "f_lotus" ) || tile.vegetation == "f_plant_seed" ) ? shape::pad :
                                         !fp3d_models::family() && !fp3d_models::undead() && tile.vegetation.compare( 0, 7, "t_grass" ) == 0 ?
                                         shape::grass : shape::plant;
                // The original tree sprite has translucent pixels joining its branches.
                const bool tree = tile.vegetation == tile.terrain &&
                                  tile.vegetation_height >= fp3d_camera::floor_height;
                model_key plant{ plant_type, plant_type == shape::pad ? 0.f : tile.vegetation_height };
                if( fp3d_models::undead() && plant_type == shape::plant ) {
                    plant.param_y = fp3d_models::udp_plant_width( tile.vegetation, tile.vegetation_height );
                }
                if( !tree && plant_type != shape::pad &&
                    tile.vegetation.compare( 0, 6, "t_tree" ) != 0 &&
                    tile.vegetation != "f_decorative_tree" && tile.vegetation != "f_mutant_tree_sprout" &&
                    tile.vegetation.compare( 0, 8, "t_bamboo" ) != 0 ) {
                    plant.plant_art = "$plant:" + tile.vegetation;
                }
                if( iris_materials && !preview ) {
                    plant.iris_terrain_material = iris_materials->resolve(
                            fp3d_iris::vegetation_material( tile.vegetation, tree ) ).value_or( -1 );
                }
                std::optional<std::array<float, 4>> plant_tint;
                if( tile.vegetation == "t_bamboo_dead" ) {
                    plant_tint = { tint, .55f * tint, .32f * tint, 1.f };
                } else if( tile.vegetation == "t_tree_apple_vitrified" ||
                           tile.vegetation == "t_vitrified_bush" || tile.vegetation == "t_vitrified_tree" ) {
                    plant_tint = { .28f * tint, .30f * tint, .48f * tint, 1.f };
                }
                float root = storey + water_height;
                if( tile.furniture && tile.vegetation.compare( 0, 12, "f_dirtmound_" ) == 0 ) {
                    const auto &mound = fp3d_furniture::parts( tile.furniture->shape );
                    if( !mound.empty() ) { root += mound.front().top * .86f; }
                }
                add_instance( plant, *uv, root, plant_tint, false, nullptr, tree ? .12f : 0.f );
                ++result.plant_count;
            } else {
                ++result.missing;
            }
        }
        if( tile.furniture ) {
            const auto &furniture = *tile.furniture;
            const auto &parts = fp3d_models::object_parts( furniture.shape, furniture.id );
            if( !parts.empty() ) {
                model_key furniture_model{ shape::furniture };
                furniture_model.furniture_id = furniture.id;
                furniture_model.furniture_shape = furniture.shape;
                furniture_model.bed_links = fp3d_scene::bed_links( tile, known_cell );
                const unsigned automatic_turns = furniture_model.bed_links ? 0 :
                                                 4 - fp3d_scene::furniture_facing( tile, known_cell );
                furniture_model.quarter_turns = ( automatic_turns + tile.furniture_turns ) % 4;
                const auto *prop = fp3d_furniture::world_prop( furniture.id );
                const bool per_face_material = fp3d_models::family() || prop || furniture.shape == furniture_kind::rack ||
                                               furniture.shape == furniture_kind::road_barricade ||
                                               furniture.shape == furniture_kind::udp_terminal ||
                                               furniture.shape == furniture_kind::udp_air_conditioner ||
                                               furniture.shape == furniture_kind::udp_water_purifier ||
                                               furniture.shape == furniture_kind::cardboard_fort ||
                                               furniture.shape == furniture_kind::stone_slab ||
                                               furniture.shape == furniture_kind::beaded_curtain ||
                                               furniture.shape == furniture_kind::open_beaded_curtain ||
                                               furniture.shape == furniture_kind::building_rubble;
                const bool stone = fp3d_models::undead() && fp3d_stone::furniture_art( furniture.id ).source != nullptr;
                const bool textured = !stone && ( fp3d_models::family() || prop ||
                                      !solid_furniture_color( furniture.shape, 0 ) ||
                                      ( fp3d_models::undead() && fp3d_materials::has_undead_panels( furniture.id ) ) ) &&
                                      ( per_face_material ?
                                      fp3d_materials::lookup_furniture_gpu( furniture.id, 0 ).side.has_value() :
                                      furniture.shape != furniture_kind::udp_stop_sign &&
                                      fp3d_materials::lookup_gpu( "$furniture:" + furniture.id ).has_value() );
                if( stone ) {
                    const auto art = fp3d_materials::lookup_furniture_gpu( furniture.id, 0 ).side;
                    std::optional<std::array<float, 4>> fallback;
                    if( !art ) {
                        fallback = { .57f * tint, .55f * tint, .51f * tint, 1.f };
                    }
                    add_instance( furniture_model, art, storey, fallback );
                } else {
                    // Per-face furniture UVs already address the full atlas.
                    add_instance( furniture_model, textured ? unit_uv : std::nullopt, storey );
                }
                if( !preview && pickup && pickup->type == pickup_kind::furniture &&
                    pickup->tile == tile.position && !furniture_model.bed_links &&
                    std::none_of( parts.begin(), parts.end(), []( const auto &part ) {
                        return part.round || part.sphere || part.roll != 0.f;
                    } ) ) {
                    // The rectangular case gets a depth-tested frame. Irregular and
                    // round containers keep their own silhouettes and surface tint.
                    float left = .5f, right = -.5f, north = .5f, south = -.5f;
                    float bottom = parts.front().bottom, top = parts.front().top;
                    for( const auto &local : parts ) {
                        const auto part = fp3d_furniture::rotated( local, ( 4 - furniture_model.quarter_turns ) % 4 );
                        left = std::min( left, part.x - part.width * .5f );
                        right = std::max( right, part.x + part.width * .5f );
                        north = std::min( north, part.z - part.depth * .5f );
                        south = std::max( south, part.z + part.depth * .5f );
                        bottom = std::min( bottom, part.bottom );
                        top = std::max( top, part.top );
                    }
                    pickup_outline.emplace( fp3d_targeting::edge_outline{ { {
                            { rel.x() + left, storey + bottom, rel.y() + north },
                            { rel.x() + right, storey + bottom, rel.y() + north },
                            { rel.x() + right, storey + bottom, rel.y() + south },
                            { rel.x() + left, storey + bottom, rel.y() + south }
                        } }, top - bottom, pickup_edge_color } );
                }
                const auto crop = [&]() -> fp3d_models::planting {
                    if( fp3d_models::undead() ) { return fp3d_models::udp_planting( furniture ); }
                    if( furniture.shape == furniture_kind::gap_pot ) {
                        return { furniture.id == "f_indoor_plant_y" ? .57f : .50f, .57f, parts[2].top };
                    }
                    if( furniture.id == "f_planter_seedling" ) { return { .26f, .47f, parts[1].top }; }
                    if( furniture.id == "f_planter_mature" ) { return { .52f, .66f, parts[1].top }; }
                    if( furniture.id == "f_planter_harvest" || furniture.id == "f_planter_unharvested_overgrown" ) {
                        return { .65f, .66f, parts[1].top };
                    }
                    return {};
                }();
                if( crop.width > 0 ) {
                    const std::string plant_art = "$plant:" + furniture.id;
                    if( const auto shoots = fp3d_materials::lookup_horizons_gpu( plant_art ) ) {
                        model_key plant = crop.height > 0 ? model_key{ shape::plant, crop.height, crop.width } :
                                          model_key{ shape::pad, crop.width };
                        if( crop.height > 0 ) { plant.plant_art = plant_art; }
                        if( iris_materials && !preview ) {
                            plant.iris_terrain_material = iris_materials->resolve(
                                    fp3d_iris::vegetation_material( furniture.id, false ) ).value_or( -1 );
                        }
                        // The ground-card helper has a 15 mm anti-z-fighting bias.
                        add_instance( plant, shoots, storey + crop.soil - ( fp3d_models::undead() ? .013f : 0.f ) );
                        ++result.plant_count;
                    }
                }
                if( std::any_of( parts.begin(), parts.end(), []( const fp3d_furniture::part &part ) {
                return part.glass;
                } ) ) {
                    furniture_model.type = shape::furniture_glass;
                    furniture_model.clear_glass = clear_glass && !preview;
                    furniture_model.iris_glass_material = preview ? std::nullopt : glass_id( furniture.id );
                    add_instance( furniture_model, std::nullopt, storey,
                                  furniture_model.clear_glass ? clear_glass_color :
                                  std::array<float, 4>{ .57f, .83f, .94f, .27f }, true );
                }
                if( furniture.shape == furniture_kind::street_light ) {
                    furniture_model.type = shape::furniture_light_head;
                    add_instance( furniture_model, std::nullopt, storey,
                                  std::array<float, 4>{ .58f, .63f, .67f, 1.f } );
                    furniture_model.param_x = 1.f;
                    add_instance( furniture_model, std::nullopt, storey,
                                  std::array<float, 4>{ .95f, .92f, .76f, 1.f }, true );
                } else if( furniture.shape == furniture_kind::kiln ) {
                    furniture_model.type = shape::kiln_fire;
                    add_instance( furniture_model, std::nullopt, storey,
                                  std::array<float, 4>{ 1, 1, 1, 1 }, true );
                }
                ++result.furniture_count;
            }
        }
        const auto *above = known_cell( tile.position + tripoint_rel_ms::above );
        const auto *grade_support = include_landscape ? fp3d_ramp::support( tile, known_cell ) : nullptr;
        const bool sloped_railing = grade_support && grade_support != &tile;
        if( !preview && sloped_railing && above && fp3d_ramp::covered( *grade_support,
                known_cell( grade_support->position + tripoint_rel_ms::above ) ) ) {
            return;
        }
        const auto grade = sloped_railing ? fp3d_ramp::plane( *grade_support, known_cell ) :
                           fp3d_ramp::surface{};
        const float bounced = tint * ( .18f + .44f * std::clamp( scene.sky.daylight, 0.f, 1.f ) );
        const auto under_tint = std::array<float, 4>{ bounced, bounced, bounced, 1.f };
        // Native fallback uses an artistic underside tint. Iris uses the
        // material albedo and the actual light in the air below the slab.
        const bool native_deck_tint = !iris_materials;
        // A presentation cut must not let daylight through the physical roof.
        const auto *physical_roof = physical_above();
        const bool clear_overhead = !tile.ceiling_present && !tile.cutaway_ceiling &&
                                    !( physical_roof && physical_roof->floor_present && !physical_roof->open_air );
        if( include_landscape && tile.ceiling_present && !lifted_ceiling && !tile.glass_ceiling &&
            !vehicle_roofs.ceilings.count( tile.position ) &&
            !fp3d_scene::upper_floor_owns_cap( above ) &&
            tile.terrain.compare( 0, 9, "t_treetop" ) != 0 ) {
            const auto uv = fp3d_materials::lookup_gpu( tile.ceiling_surface.empty() ?
                            "t_floor" : tile.ceiling_surface );
            const bool metal = metal_deck( tile.ceiling_surface );
            add_instance( { shape::ceiling }, uv, storey + fp3d_camera::floor_height - .08f,
                          metal && native_deck_tint ? std::optional( under_tint ) : std::nullopt,
                          metal && native_deck_tint, nullptr, 0.f,
                          tile.ceiling_surface.empty() ? "t_floor" : tile.ceiling_surface );
        }
        if( fp3d_snapshot::is_glass_roof( tile.terrain ) ) {
            tile_pane( pane_shape::skylight, storey, std::nullopt );
        }
        if( tile.ceiling_present && !lifted_ceiling && tile.glass_ceiling &&
            !( above && fp3d_snapshot::is_glass_roof( above->terrain ) ) ) {
            tile_pane( pane_shape::skylight, storey + fp3d_camera::floor_height - .08f, std::nullopt );
        }
        if( fp3d_scene::stair_flight_visible( tile, above ) ) {
            if( const auto uv = fp3d_materials::lookup_gpu( fp3d_materials::terrain_key( tile ) ) ) {
                const auto section = tile.stairs.value_or( fp3d_snapshot::stair_section{} );
                model_key stair_model{ shape::stairs };
                stair_model.stair_rows = section.rows;
                stair_model.stair_south = section.south;
                add_instance( stair_model, fp3d_geometry::stair_uv( *uv, section ), storey );
                ++result.stair_count;
            } else {
                ++result.missing;
            }
        }
        if( include_landscape && tile.terrain == "t_wood_stairs_up_half" ) {
            add_instance( { shape::stair_stringers },
                          fp3d_materials::lookup_gpu( fp3d_materials::terrain_key( tile ) ), storey );
        }
        model_key model{ shape::floor };
        const char *guardrail_ground = fp3d_snapshot::guardrail_ground( tile.terrain );
        const bool prison_barrier = fp3d_snapshot::is_prison_barrier( tile.terrain );
        const auto *world_prop = fp3d_furniture::world_prop( tile.terrain );
        const bool picket_barrier = tile.terrain == "t_fence" ||
                                    fp3d_snapshot::is_picket_gate( tile.terrain );
        const bool metal_barrier = tile.terrain == "t_metal_railing" || tile.terrain == "t_fence_metal" ||
                                   fp3d_snapshot::is_metal_gate( tile.terrain );
        const bool glass_door = tile.terrain.find( "door" ) != std::string::npos &&
                                tile.terrain.find( "glass" ) != std::string::npos;
        const auto wall_at = [&]( const tripoint_rel_ms &direction ) {
            return fp3d_scene::wall_neighbour( known_cell( tile.position + direction ) );
        };
        terrain_index::opening_orientation fresh_orientation;
        terrain_index::opening_orientation *stored_orientation = nullptr;
        const auto topology = [&]() -> terrain_index::opening_orientation & {
            if( !stored_orientation ) {
                // All cached queries stay on the tile's storey. Pointer-room
                // cuts only remove neighbours above the avatar and may change
                // without a terrain revision. Keep those queries uncached.
                const bool stable_neighbours = !overhead || !scene.camera_cutaway ||
                                               tile.position.z() <= scene.origin.z();
                stored_orientation = !preview && stable_neighbours && cache &&
                                     scene.camera_geometry && scene.geometry_generation &&
                                     !qa_no_orientation_cache ?
                                     &terrain.orientation_at( &tile - scene.cells.data(), fresh_orientation ) :
                                     &fresh_orientation;
            }
            return *stored_orientation;
        };
        const auto read_orientation = []( auto &slot, const auto &calculate ) {
            if( !slot ) {
                slot = calculate();
            }
            return *slot;
        };
        const auto cached_fence_links = [&] {
            return read_orientation( topology().fence, [&] {
                return fp3d_scene::fence_links( tile, known_cell );
            } );
        };
        const auto orient_opening = [&] {
            model.upper_floor = !preview && fp3d_scene::upper_floor_owns_cap( above );
            model.quarter_turns = read_orientation( topology().turned, [&] {
                return fp3d_scene::opening_turn( tile, known_cell );
            } );
        };
        float base_height = storey;
        if( include_landscape && ( tile.kind == kind::ladder || tile.kind == kind::downspout ) ) {
            model_key climb{ shape::climb };
            climb.door_kind = tile.kind;
            climb.param_x = tile.goes_up ? 1.f : 0.f;
            climb.quarter_turns = ( 4 - fp3d_furniture::facing( furniture_kind::cabinet,
            { wall_at( tripoint_rel_ms::north ), wall_at( tripoint_rel_ms::east ),
              wall_at( tripoint_rel_ms::south ), wall_at( tripoint_rel_ms::west ) } ) ) % 4;
            add_instance( climb, fp3d_materials::lookup_gpu( tile.terrain == "t_vitrified_downspout" ?
                          "t_vitrified_floor" : "t_metal_floor" ), storey );
        }
        const bool connected_prop = world_prop && fp3d_snapshot::is_connected_fence_prop( tile.terrain );
        if( tile.is_ramp ) {
            if( !preview && fp3d_ramp::covered( tile, above ) ) {
                return;
            }
            const auto plane = fp3d_ramp::plane( tile, known_cell );
            model.type = shape::ramp;
            model.param_x = plane.dx;
            model.param_y = plane.dy;
            base_height += plane.center;
        } else if( include_landscape && world_prop ) {
            model.type = shape::built_terrain;
            model.terrain_id = tile.terrain;
            if( connected_prop ) {
                const auto links = cached_fence_links();
                for( size_t i = 0; i < links.size(); ++i ) {
                    model.fence_links |= static_cast<unsigned>( links[i] ) << i;
                }
            } else {
                if( world_prop->linear || world_prop->wall_fixture ) {
                    model.quarter_turns = read_orientation( topology().prop_turn, [&] {
                        return fp3d_scene::world_prop_turn( tile, *world_prop, known_cell );
                    } );
                }
            }
        } else if( fp3d_snapshot::broken_glass_wall( tile.terrain ) ||
                   ( include_landscape && ( fp3d_scene::glass_wall( tile ) ||
                                            tile.terrain == "t_glass_railing" ) ) ) {
            model.type = shape::glass_barrier;
            model.terrain_id = tile.terrain;
            model.upper_floor = !preview && !lifted_ceiling && fp3d_scene::glass_wall_under_ceiling( tile, above );
            const auto links = read_orientation( topology().glass, [&] {
                return fp3d_scene::glass_barrier_links( tile, known_cell );
            } );
            for( size_t i = 0; i < links.size(); ++i ) {
                model.fence_links |= static_cast<unsigned>( links[i] ) << i;
            }
            if( !fp3d_snapshot::broken_glass_wall( tile.terrain ) ) {
                auto pane = model;
                pane.type = shape::barrier_pane;
                pane.clear_glass = clear_glass && !preview;
                pane.iris_glass_material = preview ? std::nullopt :
                                           glass_id( fp3d_scene::closed_glass_shutter( tile.terrain ) ?
                                                     "t_reinforced_glass" : tile.terrain );
                const float opacity = tile.terrain.find( "frosted" ) != std::string::npos ? .60f : .30f;
                add_instance( pane, std::nullopt, storey,
                              pane.clear_glass ? clear_glass_color :
                              std::array<float, 4>{ .56f * tint, .84f * tint, .94f * tint, opacity }, true );
            } else if( clear_glass && !preview ) {
                model.clear_glass = true;
                add_glass_shards( model );
            }
        } else if( include_landscape && ( tile.kind == kind::fence ||
                   fp3d_snapshot::is_chain_gate( tile.terrain ) ||
                   fp3d_snapshot::is_metal_gate( tile.terrain ) ||
                   fp3d_snapshot::is_picket_gate( tile.terrain ) ||
                   tile.terrain == "t_column" || tile.terrain == "t_pillar" ||
                   tile.terrain == "t_little_column" || tile.terrain == "t_column_halfway" ) ) {
            const auto links = prison_barrier ? read_orientation( topology().prison, [&] {
                return fp3d_scene::prison_barrier_links( tile, known_cell );
            } ) : cached_fence_links();
            model.terrain_id = tile.terrain;
            for( size_t i = 0; i < links.size(); ++i ) {
                model.fence_links |= static_cast<unsigned>( links[i] ) << i;
            }
            if( fp3d_snapshot::fence_gate_open( tile.terrain ) ) {
                model.door_swing = read_orientation( topology().gate_swing, [&] {
                    return fp3d_scene::door_inward( tile, fp3d_snapshot::chain_gate_along_x( links ),
                                                    false, known_cell );
                } );
            }
            model.type = fp3d_snapshot::is_chain_gate( tile.terrain ) ? shape::chain_gate :
                         fp3d_snapshot::terrain_model_parts( tile.terrain, links ).empty() ?
                         shape::fence : shape::built_terrain;
        } else if( tile.kind == kind::wall && tile.vegetation.empty() &&
            tile.terrain != "t_column" && tile.terrain != "t_pillar" &&
            tile.terrain != "t_little_column" && tile.terrain != "t_column_halfway" ) {
            model.type = shape::capped_wall;
            if( fp3d_stone::wall( tile.terrain ) ) {
                model.terrain_id = tile.terrain;
            }
            if( !preview && fp3d_scene::upper_floor_owns_cap( above ) ) {
                model.type = shape::open_wall;
                model.param_x = open_wall_height_offset( *above );
            }
            if( lower_wall ) {
                model.type = shape::capped_wall;
                model.param_x = fp3d_scene::cutaway_wall_height - fp3d_camera::floor_height;
            }
        } else if( tile.kind == kind::closed_door || tile.kind == kind::open_door ||
                   tile.kind == kind::damaged_door || ( include_landscape && tile.kind == kind::glass ) ) {
            if( !include_landscape && glass_door ) { return; }
            model.type = shape::door;
            model.door_kind = tile.kind;
            model.terrain_id = tile.terrain;
            const auto closed = tile.kind == kind::open_door ?
                                fp3d_snapshot::closed_door_id( tile.terrain ) : std::string{};
            model.glass_door = glass_door && !fp3d_snapshot::broken_glass_door( tile.terrain );
            orient_opening();
            if( !closed.empty() ) {
                model.door_swing = read_orientation( topology().door_swing, [&] {
                    return fp3d_scene::door_inward( tile, !model.quarter_turns, true, known_cell );
                } );
                model.door_partner_side = read_orientation( topology().door_partner_side, [&] {
                    return fp3d_scene::wooden_door_partner( tile, !model.quarter_turns, known_cell );
                } );
            }
            if( tile.kind == kind::glass || ( model.glass_door && model.door_swing ) ) {
                const pane_shape pane = !model.door_swing ?
                                        ( model.quarter_turns ? pane_shape::turned_glass : pane_shape::full_glass ) :
                                        model.quarter_turns ?
                                        ( model.door_swing > 0 ? pane_shape::turned_open_glass_in :
                                          pane_shape::turned_open_glass_out ) :
                                        ( model.door_swing > 0 ? pane_shape::open_glass_in :
                                          pane_shape::open_glass_out );
                tile_pane( pane, storey, std::nullopt,
                           tile.terrain.find( "frosted" ) != std::string::npos ? .60f : .32f );
            } else if( clear_glass && !preview && fp3d_snapshot::broken_glass_door( tile.terrain ) ) {
                model.clear_glass = true;
                add_glass_shards( model );
            }
        } else if( tile.kind == kind::window ) {
            model.type = shape::window;
            orient_opening();
            window_wall = read_orientation( topology().window_wall, [&] {
                return fp3d_scene::window_surround( tile, model.quarter_turns, known_cell );
            } );
            if( fp3d_snapshot::broken_window_glass( tile.terrain ) ) {
                model_key shards{ shape::glass_shards };
                shards.quarter_turns = model.quarter_turns;
                add_glass_shards( shards );
            } else if( tile.pane == fp3d_snapshot::window_pane::glazed ) {
                tile_pane( model.quarter_turns ? pane_shape::turned_window : pane_shape::window,
                           storey, fp3d_materials::lookup_gpu( "$window:" + tile.terrain ) );
            }
            if( tile.pane == fp3d_snapshot::window_pane::covered ) {
                if( peek_window && *peek_window == tile.position ) {
                    const auto fabric = fp3d_materials::lookup_gpu( "$window:" + tile.terrain );
                    tile_pane( model.quarter_turns ? pane_shape::turned_window : pane_shape::window,
                               storey, fabric, .22f, false );
                    if( fabric ) {
                        panes.back().instance.offset[3] = fp3d_gpu::soft_curtain_material;
                    }
                } else {
                    model_key curtain{ shape::curtain };
                    curtain.quarter_turns = model.quarter_turns;
                    add_instance( curtain, fp3d_materials::lookup_gpu( "$window:" + tile.terrain ),
                                  storey, {}, true );
                }
            }
        } else if( ( include_landscape || !memory ) && !tile.exterior_only &&
                   water_height < 0 ) {
            model.type = shape::water;
            model.native_transparent_water = basic_native_lighting && !preview;
            if( !memory ) {
                const bool deep = tile.water ? tile.water->depth == fp3d_snapshot::water_depth::deep :
                                  tile.terrain.find( "_dp" ) != std::string::npos;
                model.surface = deep ?
                                reflective_surface::water_deep : reflective_surface::water_shallow;
                if( iris_water_materials && !preview ) {
                    model.iris_water_material = iris_water_materials->resolve( fp3d_iris::terrain_material( tile ) );
                }
            }
            model.water_sky = clear_overhead && tile.position.z() >= 0;
            base_height += water_height;
        } else if( fp3d_pit::has_model( &tile ) ) {
            model.type = shape::pit;
            model.fence_links = fp3d_pit::mesh_links( tile.position, known_cell );
        } else if( include_landscape && tile.kind == kind::obstacle ) {
            model.type = shape::obstacle;
        } else if( ( preview || !vehicle_roofs.floors.count( tile.position ) ) &&
                   ( include_landscape || ( rel.z() == 0 && !memory ) ) &&
                   ( tile.kind == kind::floor || ( include_landscape &&
                     ( tile.kind == kind::ladder || tile.kind == kind::downspout ) ) ) &&
                   fp3d_scene::has_landing_floor( tile ) &&
                   !tile.exterior_only && tile.terrain.compare( 0, 9, "t_treetop" ) != 0 &&
                   water_height == 0 &&
                   !fp3d_snapshot::is_glass_roof( tile.terrain ) ) {
            model.type = shape::floor;
            if( fp3d_stone::ground( tile.terrain ) ) {
                model.terrain_id = tile.terrain;
            }
            if( !memory && ( wet_pavement || record_static ) && clear_overhead ) {
                const auto pavement = fp3d_scene::classify_pavement( tile.terrain );
                if( pavement == fp3d_scene::pavement_surface::concrete ) {
                    wet_surface = reflective_surface::concrete;
                } else if( pavement == fp3d_scene::pavement_surface::asphalt ) {
                    wet_surface = reflective_surface::asphalt;
                }
                if( wet_pavement ) {
                    model.surface = wet_surface;
                }
            }
        } else {
            return;
        }

        const bool floor_metal = tile.metal_deck_railing || metal_deck( tile.terrain );
        const bool plant_ground = tile.terrain == tile.vegetation &&
                                  tile.terrain.compare( 0, 7, "t_grass" ) != 0;
        std::optional<std::string> connected_key;
        const auto tile_material_key = [&]() -> const std::string & {
            if( tile.ground_connections < 0 && tile.roof_connections < 0 &&
                tile.wood_wall_tile.first < 0 ) {
                return tile.terrain;
            }
            if( !connected_key ) {
                connected_key = fp3d_materials::terrain_key( tile );
            }
            return *connected_key;
        };
        const auto floor_material_key = [&]() -> const std::string & {
            static const std::string metal = "t_metal_floor_no_roof";
            static const std::string dirt = "t_dirt";
            if( tile.kind == kind::ladder ) {
                static const std::string concrete = "t_concrete";
                return concrete;
            }
            if( fp3d_models::family() && tile.terrain == tile.vegetation &&
                tile.terrain.compare( 0, 7, "t_grass" ) == 0 ) {
                static const std::string grass = "t_grass";
                return grass;
            }
            return tile.metal_deck_railing ? metal : plant_ground ? dirt : tile_material_key();
        };
        const auto floor_profile = [&]() {
            model_key floor{ shape::floor };
            floor.param_x = grade.dx;
            floor.param_y = grade.dy;
            floor.metal_deck = floor_metal;
            const auto mask = chunk ? chunk->shore : terrain.shore.shore_in(
                                  terrain_index::shore_cache::block_of( tile.position ) );
            floor.building_height = ( mask & terrain_index::shore_cache::cell_bit( tile.position ) ) ?
                                    -.26f : -.08f;
            return floor;
        };
        std::optional<fp3d_materials::uv_rect> uv;
        std::optional<std::array<float, 4>> fallback;
        if( model.door_kind == kind::glass || model.glass_door || model.type == shape::glass_barrier ) {
            fallback = std::array<float, 4>{ .46f * tint, .52f * tint, .56f * tint, 1.f };
        } else if( model.type == shape::fence || model.type == shape::chain_gate ) {
            const bool timber = tile.terrain.compare( 0, 13, "t_chickenwire" ) == 0 ||
                                tile.terrain == "t_screened_porch_wall" || tile.terrain == "t_fence_post";
            fallback = timber ? std::array<float, 4>{ .49f * tint, .34f * tint, .19f * tint, 1.f } :
                       std::array<float, 4>{ .54f * tint, .58f * tint, .60f * tint, 1.f };
        } else if( guardrail_ground ) {
            fallback = std::array<float, 4>{ .53f * tint, .57f * tint, .60f * tint, 1.f };
        } else if( picket_barrier ) {
            uv = fp3d_materials::picket_wood_gpu();
            if( !uv ) {
                fallback = std::array<float, 4>{ .76f * tint, .74f * tint, .68f * tint, 1.f };
            }
        } else if( prison_barrier ) {
            fallback = std::array<float, 4>{ .68f * tint, .69f * tint, .70f * tint, 1.f };
        } else if( metal_barrier ) {
            fallback = std::array<float, 4>{ .49f * tint, .54f * tint, .56f * tint, 1.f };
        } else if( world_prop && model.type == shape::built_terrain ) {
            const auto art = fp3d_materials::lookup_furniture_gpu( tile.terrain, 0 ).side;
            uv = connected_prop || !art || tile.terrain == "t_drystone_wall_half" ? art : unit_uv;
            if( connected_prop && world_prop->black_glass ) {
                fallback = std::array<float, 4>{ .27f * tint, .30f * tint, .38f * tint, 1.f };
            }
            if( !uv ) {
                fallback = connected_prop ? std::array<float, 4>{ .55f * tint, .53f * tint, .47f * tint, 1.f } :
                           std::array<float, 4>{ tint, tint, tint, 1.f };
            }
        } else if( model.type == shape::built_terrain ) {
            if( fp3d_snapshot::is_wood_fence_gate( tile.terrain ) ) {
                uv = tile.terrain.compare( 0, 9, "t_privacy" ) == 0 ?
                     fp3d_materials::lookup_gpu( "$fence:t_privacy_fence" ) :
                     fp3d_materials::lookup_furniture_gpu( "t_splitrail_fence", 0 ).side;
                if( !uv ) {
                    fallback = std::array<float, 4>{ .43f * tint, .29f * tint, .18f * tint, 1.f };
                }
            } else {
                uv = fp3d_materials::lookup_gpu( tile.kind == kind::fence ? "$fence:" + tile.terrain : "t_concrete" );
            }
        } else if( fp3d_snapshot::broken_glass_door( tile.terrain ) ) {
            fallback = std::array<float, 4>{ .71f * tint, .69f * tint, .66f * tint, 1.f };
        } else if( model.type == shape::door && model.door_swing ) {
            uv = fp3d_materials::lookup_gpu( fp3d_snapshot::closed_door_id( tile.terrain ) );
        } else if( model.type == shape::window ) {
            if( window_wall ) {
                uv = fp3d_materials::lookup_gpu( fp3d_materials::terrain_key( *window_wall ) );
            }
            if( !uv ) {
                uv = fp3d_materials::lookup_gpu( fp3d_scene::default_window_surround( tile ) );
            }
            if( !uv ) {
                uv = fp3d_materials::lookup_gpu( "t_wall" );
            }
        } else {
            uv = fp3d_materials::lookup_gpu( model.type == shape::floor ? floor_material_key() :
                                             tile_material_key() );
        }
        if( include_landscape && tile.floor_present && !tile.open_air && !tile.goes_down &&
            ( preview || !vehicle_roofs.floors.count( tile.position ) ) &&
            tile.vegetation.empty() && !fp3d_snapshot::is_glass_roof( tile.terrain ) &&
            model.type != shape::floor && model.type != shape::ramp && model.type != shape::water &&
            model.type != shape::pit ) {
            auto floor = floor_profile();
            if( world_prop ) {
                const float bed = fp3d_pit::bowl_bottom( tile.terrain );
                if( bed < 0 ) {
                    floor = model_key{ shape::pit, bed };
                }
            }
            const bool covered = tile.ceiling_present || tile.glass_ceiling || tile.cutaway_ceiling;
            const bool doorway_floor = model.type == shape::window || model.type == shape::door ||
                                        model.type == shape::glass_barrier || prison_barrier;
            const char *ground = covered || doorway_floor ? "t_floor" : "t_dirt";
            std::string support_id = guardrail_ground ? guardrail_ground :
                                     tile.metal_deck_railing || fp3d_snapshot::broken_glass_door( tile.terrain ) ||
                                     fp3d_snapshot::broken_glass_wall( tile.terrain ) ? floor_material_key() : ground;
            if( floor.type == shape::pit ) {
                support_id = "t_dirt";
            } else if( tile.terrain == "t_switchgear_s" ) {
                support_id = "t_concrete";
            } else if( world_prop && tile.terrain.compare( 0, 11, "t_railroad_" ) == 0 ) {
                support_id = "t_railroad_rubble";
            }
            const auto [material, floor_uv] = support_material( ground, std::move( support_id ),
                    guardrail_ground, covered );
            add_instance( floor, floor_uv, storey + grade.center, support_fallback( floor_uv ), false,
                          nullptr, 0.f, material );
            if( floor_metal ) {
                add_instance( { shape::ceiling }, floor_uv, storey + grade.center + floor.building_height,
                              native_deck_tint ? std::optional( under_tint ) : std::nullopt, native_deck_tint );
            }
        }
        if( !uv && !fallback ) {
            ++result.missing;
            if( !memory ) {
                if( model.type == shape::capped_wall || model.type == shape::open_wall ) {
                    fallback = std::array<float, 4>{ .58f, .60f, .64f, 1 };
                } else if( model.type == shape::door ) {
                    fallback = std::array<float, 4>{ .62f, .36f, .15f, 1 };
                } else if( model.type == shape::water ) {
                    fallback = std::array<float, 4>{ .12f, .29f, .43f, 1 };
                } else if( model.type != shape::window ) {
                    fallback = std::array<float, 4>{ .32f, .36f, .28f, 1 };
                }
            } else if( model.type == shape::ramp || model.type == shape::floor || model.type == shape::pit ) {
                fallback = std::array<float, 4>{ tint * .57f, tint * .57f, tint * .57f, 1 };
            }
        }
        if( model.type == shape::floor ) {
            const auto floor = floor_profile();
            model.building_height = floor.building_height;
            model.metal_deck = floor.metal_deck;
            if( floor_metal ) {
                add_instance( { shape::ceiling }, uv, base_height + floor.building_height,
                              native_deck_tint ? std::optional( under_tint ) : std::nullopt, native_deck_tint );
            }
        } else if( sloped_railing ) {
            model.param_x = grade.dx;
            model.param_y = grade.dy;
            base_height += grade.center;
        }
        const bool native_shore_fill = uv && tile.ground_connections >= 0 &&
                                       tile.ground_connections < 15;
        const bool iris_water_bed = model.iris_water_material &&
                                    model.surface == reflective_surface::water_shallow;
        if( model.type == shape::water && ( native_shore_fill || iris_water_bed ||
                                             model.native_transparent_water ) ) {
            model_key ground{ shape::landscape_ground, 1.f, 1.f };
            if( model.native_transparent_water ) {
                const bool deep = tile.water ? tile.water->depth == fp3d_snapshot::water_depth::deep :
                                  tile.terrain.find( "_dp" ) != std::string::npos;
                const auto soil = fp3d_materials::lookup_gpu( "t_dirt" );
                const std::array<float, 4> bed_color = soil ?
                        std::array<float, 4>{ tint * .65f, tint * .70f, tint * .72f, 1.f } :
                        std::array<float, 4>{ .29f * tint, .32f * tint, .28f * tint, 1.f };
                add_instance( ground, soil, base_height - ( deep ? deep_water_depth : shallow_water_depth ),
                              bed_color );
            } else if( native_shore_fill ) {
                // The native sprite needs fill close beneath its transparent edge.
                const auto soil = fp3d_materials::lookup_gpu( "t_dirt" );
                const auto soil_color = soil ? std::array<float, 4>{ tint, tint, tint, 1.f } :
                                        std::array<float, 4>{ .48f * tint, .39f * tint, .27f * tint, 1.f };
                if( model.iris_water_material ) {
                    ground.shore = model_key::shore_geometry::native_fill;
                    result.has_iris_shore_geometry = true;
                }
                add_instance( ground, soil, base_height - .006f, soil_color );
            }
            if( iris_water_bed ) {
                // Shallow terrain has an implicit bed in CDDA. Give the pack an
                // opaque depth behind every surface tile, including the interior.
                ground.shore = model_key::shore_geometry::iris_bed;
                const auto bed_color = water_bed_texel ? std::array<float, 4>{ tint, tint, tint, 1.f } :
                                       std::array<float, 4>{ .36f * tint, .31f * tint, .255f * tint, 1.f };
                add_instance( ground, water_bed_texel, base_height - shallow_water_depth,
                              bed_color, false, nullptr, 0.f, "t_dirt" );
                result.has_iris_shore_geometry = true;
            }
        }
        if( model.type == shape::open_wall ) {
            add_wall( model, above, uv, fallback );
        } else {
            add_instance( model, uv, base_height, fallback );
        }
        if( preview ) {
            return;
        }
        if( model.type == shape::floor || model.type == shape::water || model.type == shape::pit ||
            ( world_prop && fp3d_pit::bowl_bottom( tile.terrain ) < 0 ) ) {
            ++result.floor_count;
            float layer_height = base_height + fp3d_geometry::first_ground_layer_offset +
                                 fp3d_pit::surface_height( tile.terrain );
            for( const auto &field : tile.ground_fields ) {
                if( const auto surface = fp3d_materials::lookup_gpu(
                                             fp3d_materials::ground_field_key( field ) ) ) {
                    fp3d_gpu::mesh_instance layer;
                    layer.offset = { static_cast<float>( rel.x() ), layer_height,
                                     static_cast<float>( rel.y() ), fp3d_gpu::lit_texture_without_cutout };
                    layer.uv_rect = { surface->left, surface->top, surface->right, surface->bottom };
                    layer.tint = { tint, tint, tint, 1.f };
                    // Flat land decals (blood, debris and similar fields) must
                    // supply the pack's terrain G-buffer, not just colortex0.
                    // Keep the native blended path for water and packs without
                    // a terrain cutout program.
                    if( iris_ground_cutout && iris_materials && model.type == shape::floor ) {
                        fp3d_iris::virtual_material decal;
                        decal.native_id = "cdda:" + field.id;
                        // Generic solid material semantics, not foliage or water.
                        layer.offset[3] = -.1f;
                        const bool attenuated = scene.camera_geometry && overhead &&
                                                memory && rel.z() >= 0 && !tile.exterior_only;
                        iris_ground_layers.push_back( { layer,
                            iris_materials->resolve( decal ).value_or( -1 ), attenuated } );
                    } else {
                        ground_layers.push_back( layer );
                    }
                    layer_height += fp3d_geometry::ground_layer_spacing;
                }
            }
        } else if( model.type == shape::ramp ) {
            ++result.ramp_count;
        } else if( model.type == shape::door ) {
            ++result.door_count;
        } else if( model.type == shape::window ) {
            ++result.window_count;
        } else {
            ++result.wall_count;
            result.uncapped_walls += model.type == shape::open_wall;
        }
    };
    enum class chunk_visibility : std::uint8_t {
        culled, partial, inside, covered, casts_only, casts_all
    };
    std::vector<chunk_visibility> chunk_views;
    chunk_views.reserve( terrain.chunks.size() );
    std::optional<fp3d_gpu::camera_coverage> coverage;
    unsigned blockers = 0;
    static const bool occlusion_disabled = SDL_getenv( "CDDA_FP3D_DISABLE_EARLY_OCCLUSION" );
    const bool photon_coverage = verified_iris_camera_coverage && iris_materials && !basic_native_lighting;
    const bool native_coverage = basic_native_lighting && !iris_opaque && !iris_water_materials &&
                                 !iris_shadow_materials;
    // Arbitrary pack vertex programs can move opaque geometry. Only the
    // separately verified Photon program uses this camera-pass proof.
    // The same conservative depth grid and chunk classifier serve all
    // cameras. Only the source of the occluding faces differs. A peer uses
    // its received cells exclusively, never a lookup in the simulation map.
    const bool can_cover_terrain = !occlusion_disabled && cache && cache->early_camera_culling &&
                                  ( native_coverage || photon_coverage ) && include_landscape &&
                                  ( scene.camera_geometry || scene.peer_terrain_serial ) &&
                                  !blueprint && !pickup && !terrain.plain_cells.empty() &&
                                  std::isfinite( pose.eye.x ) && std::isfinite( pose.eye.y ) &&
                                  std::isfinite( pose.eye.height );
    if( can_cover_terrain && !overhead && !scene.camera_cutaway && !scene.peer_cutaway ) {
        const int eye_level = std::floor( pose.eye.height / fp3d_camera::floor_height );
        const int eye_x = std::floor( pose.eye.x + .5f );
        const int eye_z = std::floor( pose.eye.y + .5f );
        const auto eye_position = scene.origin + tripoint_rel_ms( eye_x, eye_z, eye_level );
        const auto *eye_cell = terrain.cells.get( eye_position );
        if( eye_cell && eye_cell->kind != kind::wall && !eye_cell->open_air ) {
            const float base = eye_level * fp3d_camera::floor_height;
            // Work close to the camera: farther single-tile occluders are
            // unlikely to cover an entire section, and cost more to collect.
            constexpr int max_ring = 5;
            constexpr unsigned max_blockers = 12;
            constexpr float half = fp3d_scene::wall_width * .5f - .003f;
            for( int ring = 1; ring <= max_ring && blockers < max_blockers; ++ring ) {
                for( int dz = -ring; dz <= ring && blockers < max_blockers; ++dz ) {
                    for( int dx = -ring; dx <= ring && blockers < max_blockers; ++dx ) {
                        if( std::max( std::abs( dx ), std::abs( dz ) ) != ring ) {
                            continue;
                        }
                        const auto p = eye_position + tripoint_rel_ms( dx, dz, 0 );
                        const auto *tile = terrain.cells.get( p );
                        if( !tile || tile->kind != kind::wall || tile->water ||
                            tile->known != fp3d_snapshot::knowledge::visible ||
                            !terrain.plain_cells[tile - scene.cells.data()] ||
                            ( photon_coverage && tile->terrain != "t_wall" ) ) {
                            continue;
                        }
                        const auto *above = terrain.cells.get( p + tripoint_rel_ms::above );
                        if( above && fp3d_scene::water_surface_offset( *above ) < 0.f ) {
                            continue; // These wall meshes can have a lower rim.
                        }
                        const float x = eye_x + dx;
                        const float z = eye_z + dz;
                        if( !world_view.contains( x - pose.eye.x, base + fp3d_camera::floor_height * .5f -
                                                 pose.eye.height, z - pose.eye.y, 2.f ) ) {
                            continue;
                        }
                        const auto atlas_uv = fp3d_materials::lookup_gpu( fp3d_materials::terrain_key( *tile ) );
                        if( atlas_uv && !fp3d_materials::gpu_rect_is_opaque( *atlas_uv ) ) {
                            continue;
                        }
                        if( !coverage ) {
                            coverage.emplace( *camera, view.near_clip, view.far_clip );
                        }
                        const float bottom = base + .025f;
                        const float top = base + fp3d_camera::floor_height + wall_slab_offset( above ) - .025f;
                        if( std::abs( pose.eye.x - x ) > half ) {
                            // Keep the plane on the real wall face; inset only
                            // its edges so the .02 m gaps stay unoccluded.
                            const float px = x + std::copysign( fp3d_scene::wall_width * .5f, pose.eye.x - x );
                            blockers += coverage->add( { { { px, bottom, z - half }, { px, bottom, z + half },
                                    { px, top, z + half }, { px, top, z - half } } } );
                        }
                        if( blockers < max_blockers && std::abs( pose.eye.y - z ) > half ) {
                            const float pz = z + std::copysign( fp3d_scene::wall_width * .5f, pose.eye.y - z );
                            blockers += coverage->add( { { { x - half, bottom, pz }, { x + half, bottom, pz },
                                    { x + half, top, pz }, { x - half, top, pz } } } );
                        }
                    }
                }
            }
        }
    }
    const bool photon_overhead_items = photon_coverage && iris_entities && iris_shadow_materials &&
                                      overhead && scene.camera_geometry && !peek_window;
    if( can_cover_terrain && overhead && !peek_window && !target_outline &&
        scene.max_z >= scene.origin.z() && camera->elements[13] < -.15f ) {
        // Use only the visible top of still-present, opaque native floor
        // slabs. Form contiguous rectangles so tile edges are not gaps in
        // the proof. Cutting or fading a roof immediately removes that proof.
        constexpr int size = 13;
        constexpr int half_size = size / 2;
        constexpr unsigned limit = 10;
        std::unordered_map<std::string, bool> roof_art;
        const int max_level = std::min( scene.max_z - scene.origin.z(),
                                        static_cast<int>( std::floor( pose.eye.height / fp3d_camera::floor_height ) ) );
        const int min_level = std::max( scene.min_z - scene.origin.z(), max_level - 3 );
        for( int level = max_level; level >= min_level && blockers < limit; --level ) {
            const float h = level * fp3d_camera::floor_height;
            const float t = ( h - pose.eye.height ) / camera->elements[13];
            if( !( t > view.near_clip && t < view.far_clip ) ) {
                continue;
            }
            const float mx = pose.eye.x + t * camera->elements[12];
            const float mz = pose.eye.y + t * camera->elements[14];
            if( !std::isfinite( mx ) || !std::isfinite( mz ) ) {
                continue;
            }
            const int x0 = static_cast<int>( std::floor( mx + .5f ) ) - half_size;
            const int z0 = static_cast<int>( std::floor( mz + .5f ) ) - half_size;
            std::array<std::array<bool, size>, size> grid{};
            for( int z = 0; z < size; ++z ) {
                for( int x = 0; x < size; ++x ) {
                    const auto p = scene.origin + tripoint_rel_ms( x0 + x, z0 + z, level );
                    const auto *tile = terrain.cells.get( p );
                    if( !tile || tile->kind != kind::floor || tile->water || tile->open_structure_above ||
                        tile->known != fp3d_snapshot::knowledge::visible ||
                        ( photon_coverage && !photon_coverage_tile( *tile ) ) ||
                        !terrain.plain_cells[tile - scene.cells.data()] ||
                        fp3d_snapshot::hidden_by_cutaway( scene, *tile ) ||
                        vehicle_roofs.floors.count( p ) ) {
                        continue;
                    }
                    const auto [art, inserted] = roof_art.try_emplace( fp3d_materials::terrain_key( *tile ), false );
                    if( inserted ) {
                        const auto uv = fp3d_materials::lookup_gpu( art->first );
                        art->second = !uv || fp3d_materials::gpu_rect_is_opaque( *uv );
                    }
                    grid[z][x] = art->second;
                }
            }
            for( int z = 0; z < size && blockers < limit; ++z ) {
                for( int x = 0; x < size && blockers < limit; ++x ) {
                    if( !grid[z][x] ) {
                        continue;
                    }
                    int end_x = x + 1;
                    while( end_x < size && grid[z][end_x] ) {
                        ++end_x;
                    }
                    int end_z = z + 1;
                    while( end_z < size && std::all_of( grid[end_z].begin() + x, grid[end_z].begin() + end_x,
                    []( bool opaque ) { return opaque; } ) ) {
                        ++end_z;
                    }
                    for( int row = z; row < end_z; ++row ) {
                        std::fill( grid[row].begin() + x, grid[row].begin() + end_x, false );
                    }
                    if( !coverage ) {
                        coverage.emplace( *camera, view.near_clip, view.far_clip );
                    }
                    const float left = x0 + x - .497f;
                    const float right = x0 + end_x - .503f;
                    const float north = z0 + z - .497f;
                    const float south = z0 + end_z - .503f;
                    blockers += coverage->add( { { { left, h, north }, { right, h, north },
                            { right, h, south }, { left, h, south } } } );
                }
            }
        }
        result.overhead_opaque_roofs = blockers;
    }
    const auto level_bounds = world_view.project_level( terrain_index::chunk_half_width );
    for( const auto &bucket : terrain.chunks ) {
        const auto rel = bucket.anchor - scene.origin;
        const float x = rel.x() + terrain_index::chunk_half_width;
        const float y = ( rel.z() + .5f ) * fp3d_camera::floor_height;
        const float z = rel.y() + terrain_index::chunk_half_width;
        const float relative_x = x - pose.eye.x;
        const float relative_y = y - pose.eye.height;
        const float relative_z = z - pose.eye.y;
        using group = fp3d_camera::frustum::cell_group;
        // Keep the enclosing sphere for shadow queries. Only the camera
        // classification uses the flat footprint and the tallest cell radius.
        constexpr float spread = fp3d_terrain_worker::page_margin;
        static_assert( spread * spread > 2 * terrain_index::chunk_half_width *
                       terrain_index::chunk_half_width );
        const auto classification = world_view.classify_cells( relative_x, relative_y, relative_z,
                                    level_bounds, fp3d_terrain_worker::minimum_cell_radius, bucket.radius - spread );
        if( classification == group::outside ) {
            chunk_views.push_back( in_shadow_range( x, y, z, bucket.radius ) ?
                                   chunk_visibility::partial : chunk_visibility::culled );
            continue;
        }
        const bool all = classification == group::all_candidates;
        if( blockers && bucket.occlusion_bounded && !bucket.duplicate_cells &&
            ( !photon_coverage || bucket.photon_occlusion_bounded ) &&
            ( photon_coverage || !in_shadow_range( x, y, z, bucket.radius ) ) ) {
            const float floor = rel.z() * fp3d_camera::floor_height;
            const float edge = terrain_index::chunk_width - .49f;
            if( coverage->hides( { rel.x() - .51f, floor - .30f, rel.y() - .51f },
                                 { rel.x() + edge, floor + fp3d_camera::floor_height + .02f, rel.y() + edge },
                                 photon_coverage ) ) {
                const bool needs_shadow = photon_coverage &&
                                          ( iris_shadow_materials || in_shadow_range( x, y, z, bucket.radius ) );
                const auto casts = all ? chunk_visibility::casts_all : chunk_visibility::casts_only;
                chunk_views.push_back( needs_shadow ? casts : chunk_visibility::covered );
                ++result.camera_occluded_chunks;
                continue;
            }
        }
        ++result.camera_visible_chunks;
        chunk_views.push_back( all ? chunk_visibility::inside : chunk_visibility::partial );
    }
    const bool use_static_draws = cache && terrain.begin_static_draws( {
        result.material_revision, fp3d_materials::terrain_atlas_slot_count(),
        iris_materials ? iris_materials->identity() : 0,
        iris_water_materials ? iris_water_materials->identity() : 0,
        scene.origin.z(), has_material_atlas, scene.camera_geometry, allow_wall_faces, basic_native_lighting
    } );
    std::unordered_map<std::string_view, bool> static_furniture_terrain;
    const auto gather_static_tile = [&]( size_t i, terrain_index::chunk &chunk,
                                      tripoint_rel_ms static_shift, bool inside ) {
        const auto &tile = scene.cells[i];
        if( !use_static_draws ) {
            gather_tile( tile, false, &chunk, !terrain.plain_cells.empty() && terrain.plain_cells[i], inside );
            return;
        }
        const auto &input = terrain.draw_inputs[i];
        const bool plain = input.plain;
        if( !plain && !input.furniture ) {
            gather_tile( tile, false, &chunk, false, inside );
            return;
        }
        const auto rel = input.position - scene.origin;
        if( !inside && !tile_in_view( input.vegetation_height, rel ) ) {
            return;
        }
        auto *page = terrain.draw_page( chunk );
        if( !page ) {
            gather_tile( tile, false, &chunk, plain, true );
            return;
        }
        const auto local = rel - static_shift;
        auto &entry = page->slots[local.y() * terrain_index::chunk_width + local.x()];
        using state = terrain_index::static_draw_cell;
        if( entry.status == state::unbuilt && ( tile.water ||
                ( !plain && ( !tile.furniture ||
                              !can_cache_terrain( tile, fp3d_scene::water_surface_offset( tile ) < 0.f,
                                      static_furniture_terrain, true ) ) ) ) ) {
            entry.status = state::dynamic;
        }
        // Uncut plain upper floors and walls can replay the same instances.
        // The page compares the room flags of both storeys and their halo.
        // Pointer cuts can move without a publication; keep those and all
        // affected roof/shadow casters on the live path.
        if( entry.status == state::dynamic ||
            ( overhead && scene.camera_cutaway &&
              ( scene.pointer_room || input.touches_cut || input.furniture ) &&
              ( rel.z() > 0 || ( rel.z() == 0 && terrain.cells.get( input.position + tripoint_rel_ms::above ) ) ) ) ||
            ( input.wall && live_wall_seam( input.position ) ) ||
            ( input.furniture && moving_fixture( input.position ) ) ||
            ( pickup && pickup->type == pickup_kind::furniture && pickup->tile == input.position ) ||
            ( !vehicle_roofs.floors.empty() &&
              ( vehicle_roofs.floors.count( input.position ) ||
                ( input.wall && vehicle_roofs.floors.count(
                      input.position + tripoint_rel_ms::above ) ) ) ) ) {
            gather_tile( tile, false, &chunk, plain, true );
            return;
        }
        if( entry.status == state::cached ) {
            const bool remembered = input.remembered;
            const bool dim = remembered && overhead && scene.camera_geometry && rel.z() >= 0;
            const bool wet = wet_pavement && !remembered;
            for( size_t j = entry.first; j < entry.first + entry.count; ++j ) {
                const auto &draw = page->records[j];
                const auto id = dim ? terrain.dimmed_model( draw.dry_model ) :
                                wet ? draw.wet_model : draw.dry_model;
                auto instance = draw.instance;
                if( plain && !input.wall ) {
                    instance.tint = plain_floor_tint( remembered, rel.z(), entry.missing != 0 );
                }
                instance.offset[0] += static_shift.x();
                instance.offset[2] += static_shift.y();
                submit_terrain( *terrain.static_draw_models[id], instance, nullptr, id );
            }
            result.floor_count += entry.floors;
            result.wall_count += entry.walls;
            result.uncapped_walls += entry.uncapped;
            result.furniture_count += entry.furniture;
            result.missing += entry.missing;
            ++result.static_draw_hits;
            return;
        }
        entry.first = page->records.size();
        record_static = page;
        invalid_static_route = false;
        const auto counters = std::array{ result.floor_count, result.wall_count, result.uncapped_walls,
                                          result.furniture_count, result.missing };
        gather_tile( tile, false, &chunk, plain, true );
        record_static = nullptr;
        if( invalid_static_route ) {
            page->records.resize( entry.first );
            entry.status = state::dynamic;
            return;
        }
        entry.count = page->records.size() - entry.first;
        // Keep horizontal offsets page-local across snapshot shifts. Height
        // stays relative to the level in the draw-list layout key.
        for( size_t j = entry.first; j < entry.first + entry.count; ++j ) {
            auto &instance = page->records[j].instance;
            instance.offset[0] -= static_shift.x();
            instance.offset[2] -= static_shift.y();
        }
        entry.floors = result.floor_count - counters[0];
        entry.walls = result.wall_count - counters[1];
        entry.uncapped = result.uncapped_walls - counters[2];
        entry.furniture = result.furniture_count - counters[3];
        entry.missing = result.missing - counters[4];
        entry.status = state::cached;
        ++result.static_draw_builds;
    };
    if( include_landscape ) {
        // Spans retain snapshot order, including non-consecutive runs of the same chunk.
        for( const auto &span : terrain.chunk_spans ) {
            const auto visibility = chunk_views[span.chunk_index];
            if( visibility == chunk_visibility::covered ) {
                result.camera_occluded_cells += span.end - span.first;
                continue;
            }
            if( visibility == chunk_visibility::culled ) {
                continue;
            }
            auto &chunk = terrain.chunks[span.chunk_index];
            const auto shift = chunk.anchor - scene.origin;
            gather_shadow_only = visibility == chunk_visibility::casts_only ||
                                 visibility == chunk_visibility::casts_all;
            if( gather_shadow_only ) {
                result.camera_shadow_only_cells += span.end - span.first;
            }
            const bool inside = visibility == chunk_visibility::inside ||
                                visibility == chunk_visibility::casts_all;
            for( size_t i = span.first; i < span.end; ++i ) {
                gather_static_tile( i, chunk, shift, inside );
            }
        }
        gather_shadow_only = false;
    } else {
        for( const auto &tile : scene.cells ) {
            gather_tile( tile, false, nullptr, false, true );
        }
    }
    if( blueprint && blueprint->terrain ) {
        gather_tile( *blueprint->terrain, true, nullptr, false, false );
    }

    timing.stage( "gpu_prepare_landscape_gather" );
    if( include_landscape && draw_legacy_landscape ) {
        model_key landscape_tree{ shape::plant, fp3d_geometry::landscape_tree_height };
        if( iris_materials ) {
            landscape_tree.iris_terrain_material = iris_materials->resolve(
                    fp3d_iris::vegetation_material( "t_tree", true ) ).value_or( -1 );
            landscape_tree.iris_plant_exposed = true;
        }
        for( const auto &patch : scene.landscape ) {
            const auto rel = patch.position - scene.origin;
            const float x = rel.x() + ( patch.width - 1 ) / 2.f;
            const float z = rel.y() + ( patch.depth - 1 ) / 2.f;
            const float y = rel.z() * fp3d_camera::floor_height - .06f;
            const bool has_trees = patch.wooded && patch.width >= 8 && patch.depth >= 8;
            const float tree_height = has_trees ? fp3d_geometry::landscape_tree_height : 0.f;
            const float radius = std::hypot( patch.width / 2.f + tree_height / 2.f,
                                             patch.depth / 2.f + tree_height / 2.f,
                                             std::max( patch.building_height, tree_height ) );
            if( !world_view.contains( x - pose.eye.x, y - pose.eye.height, z - pose.eye.y, radius ) &&
                !in_sun_range( x, y, z, radius ) ) {
                continue;
            }
            const auto landscape_model = [&]( model_key model,
                                             const std::optional<fp3d_materials::uv_rect> &uv,
                                             const std::string &id ) {
                if( iris_materials ) {
                    model.iris_terrain_material = iris_materials->resolve( { "cdda:" + id, {}, {} } ).value_or( -1 );
                    model.iris_terrain_solid = !uv || fp3d_materials::gpu_rect_is_opaque( *uv );
                }
                return model;
            };
            const auto append = [&]( const model_key &model,
                                     const std::optional<fp3d_materials::uv_rect> &uv,
                                     float east, float height, float south,
                                     const std::array<float, 4> &color, float textured_mode = 0.f ) {
                fp3d_gpu::mesh_instance instance;
                instance.offset = { east, height, south, uv ? textured_mode : 1.f };
                if( uv ) {
                    instance.uv_rect = { uv->left, uv->top, uv->right, uv->bottom };
                } else if( model.iris_terrain_material ) {
                    set_solid_texel( instance );
                }
                instance.tint = color;
                // Landscape patches describe outdoor surfaces, not the
                // interior of the loaded map. Keep this provenance separate
                // from native shore-fill and indoor geometry of the same shape.
                auto exterior = model;
                exterior.iris_landscape_exterior = patch.position.z() >= 0;
                exterior.iris_distant_flat_surface = model.type == shape::landscape_ground && height == y;
                groups[exterior].push_back( instance );
            };
            if( patch.ground_present ) {
                const auto uv = fp3d_materials::lookup_gpu( patch.terrain );
                const bool road = patch.terrain == "t_pavement";
                const float tint = road ? .9f : .65f;
                const std::array<float, 4> color{ tint, tint, tint, 1 };
                const bool tiled_road = road && std::abs( rel.x() ) < 104 &&
                                        std::abs( rel.y() ) < 104 && patch.width * patch.depth <= 576;
                if( tiled_road ) {
                    const auto tile = landscape_model( { shape::landscape_ground, 1, 1 }, uv, patch.terrain );
                    for( int dz = 0; dz < patch.depth; ++dz ) {
                        for( int dx = 0; dx < patch.width; ++dx ) {
                            append( tile, uv, rel.x() + dx, y, rel.y() + dz, color );
                        }
                    }
                } else {
                    append( landscape_model( { shape::landscape_ground, static_cast<float>( patch.width ),
                                               static_cast<float>( patch.depth ) }, uv, patch.terrain ),
                            uv, x, y, z, color );
                }
            }
            const bool has_building = patch.building_height > 0 && patch.width >= 8 && patch.depth >= 8;
            if( has_building ) {
                const auto wall = fp3d_materials::lookup_gpu( patch.wall_material );
                std::array<float, 4> tint{ .77f, .74f, .70f, 1 };
                if( wall ) {
                    tint = { .98f, .98f, .98f, 1 };
                } else if( patch.wall_material == "t_brick_wall" ) {
                    tint = { .65f, .35f, .29f, 1 };
                } else if( patch.wall_material == "t_concrete_wall" ) {
                    tint = { .66f, .67f, .65f, 1 };
                } else if( patch.wall_material == "t_wall_metal" ) {
                    tint = { .48f, .57f, .62f, 1 };
                } else if( patch.wall_material == "t_wall_wood" || patch.wall_material == "t_wall_log" ) {
                    tint = { .59f, .45f, .32f, 1 };
                }
                const bool near_facade = std::max( std::abs( x ), std::abs( z ) ) <=
                                         fp3d_snapshot::landscape_radius;
                const shape facade = near_facade ? shape::landscape_facade_tiled : shape::landscape_facade;
                append( landscape_model( { facade, patch.width * .72f, patch.depth * .72f, patch.building_height },
                                         wall, patch.wall_material ),
                        wall, x, y, z, tint );
                const auto roof = fp3d_materials::lookup_gpu( "t_flat_roof" );
                append( landscape_model( { shape::landscape_ground, patch.width * .76f, patch.depth * .76f },
                                         roof, "t_flat_roof" ), roof,
                        x, y + patch.building_height + .02f, z, { .96f, .96f, .96f, 1 } );
            }
            if( has_trees ) {
                if( const auto uv = fp3d_materials::lookup_gpu( "$plant:t_tree" ) ) {
                    const float tint = has_building ? .96f : patch.terrain == "t_pavement" ? .9f : .65f;
                    for( const auto &position : fp3d_geometry::landscape_tree_positions ) {
                        append( landscape_tree, uv, x + position[0], y, z + position[1],
                                { tint, tint, tint, 1.f }, fp3d_gpu::unlit_cutout( .5f ) );
                        ++result.plant_count;
                    }
                }
            }
        }
    }

    if( include_landscape && !draw_legacy_landscape && !scene.player_blind && scene.sky.visible &&
        scene.origin.z() >= 0 ) {
        using surface = fp3d_horizons::surface;
        std::map<std::pair<std::string_view, bool>, std::optional<int>> water_material_ids;
        struct distant_material {
            std::optional<fp3d_materials::uv_rect> uv;
            unsigned dh = 0;
            std::optional<int> iris;
            bool solid = false;
        };
        // Keys borrow immutable patch strings or these two frame-local IDs.
        // A new frame may have a different atlas or shader pack.
        const std::string dirt_id = "t_dirt";
        const std::string no_id;
        std::map<std::tuple<std::string_view, shape, bool>, distant_material> materials;
        const auto append = [&]( model_key model, const std::string &id, float x, float y, float z,
                                 const std::array<float, 4> &fallback, bool coarse = false,
                                 bool elevated_cap = false ) {
            auto [it, inserted] = materials.try_emplace( { id, model.type, coarse } );
            auto &material = it->second;
            auto &uv = material.uv;
            if( inserted ) {
                uv = fp3d_materials::lookup_horizons_gpu( id );
                if( uv && coarse ) {
                    const float u = ( uv->left + uv->right ) * .5f;
                    const float v = ( uv->top + uv->bottom ) * .5f;
                    uv = fp3d_materials::uv_rect{ u, v, u, v };
                }
                material.dh = dh_material_index( model, id );
                if( iris_materials ) {
                    material.iris = iris_materials->resolve( { "cdda:" + id, {}, {} } ).value_or( -1 );
                    material.solid = !uv || fp3d_materials::gpu_rect_is_opaque( *uv );
                }
            }
            model.iris_landscape_exterior = true;
            model.iris_distant_flat_surface = model.type == shape::water ||
                                            ( model.type == shape::landscape_ground && !elevated_cap );
            model.horizons = true;
            model.dh_material = material.dh;
            model.iris_terrain_material = material.iris;
            model.iris_terrain_solid = material.solid;
            fp3d_gpu::mesh_instance instance;
            instance.offset = { x, y, z, uv ? 0.f : 1.f };
            if( uv ) {
                instance.uv_rect = { uv->left, uv->top, uv->right, uv->bottom };
                instance.tint = { .83f, .83f, .83f, 1.f };
            } else {
                set_solid_texel( instance );
                instance.tint = fallback;
            }
            if( model.type == shape::plant ) {
                if( !uv ) {
                    return;
                }
                instance.offset[3] = fp3d_gpu::unlit_cutout( .5f );
                model.iris_plant_exposed = true;
            }
            if( model.type == shape::water && !model.iris_water_material ) {
                instance.offset[3] = uv ? fp3d_gpu::faded_texture_material : fp3d_gpu::faded_solid_material;
                instance.tint[3] = model.surface == reflective_surface::water_deep ?
                                   ( basic_native_lighting ? .78f : .88f ) :
                                   ( basic_native_lighting ? .50f : .68f );
                if( basic_native_lighting && uv ) {
                    instance.offset[3] = fp3d_gpu::lit_texture_without_cutout;
                }
            }
            groups[model].push_back( instance );
        };
        const auto emit_region = [&]( const fp3d_horizons::visible_region &visible,
        const fp3d_horizons::region &region, bool previous ) {
            const auto anchor = region.position - scene.origin;
            const float center_x = anchor.x() + ( region.side - 1 ) * .5f;
            const float center_z = anchor.y() + ( region.side - 1 ) * .5f;
            const float center_y = anchor.z() * fp3d_camera::floor_height + region.height * .5f;
            // Keep overhanging canopy cards and submerged beds inside the
            // bound. The camera and light can see different sides of a ridge.
            constexpr float padding = 2.f;
            const float bounds = std::hypot( region.side * .71f, region.height * .5f ) + padding;
            const bool offscreen = !world_view.contains( center_x - pose.eye.x, center_y - pose.eye.height,
                                   center_z - pose.eye.y, bounds );
            if( offscreen && ( !horizons_shadows || !in_shadow_range( center_x, center_y, center_z, bounds ) ) ) {
                return;
            }
            const half_open_rectangle<point_abs_ms> footprint( region.position.xy(),
                    region.position.xy() + point( region.side, region.side ) );
            const bool needs_clip = near_terrain.overlaps( footprint );
            if( needs_clip && near_terrain.p_min.x() <= footprint.p_min.x() &&
                near_terrain.p_min.y() <= footprint.p_min.y() &&
                near_terrain.p_max.x() >= footprint.p_max.x() &&
                near_terrain.p_max.y() >= footprint.p_max.y() ) {
                return;
            }
            for( const auto &patch : region.patches ) {
                if( !visible.includes( patch, previous ) ) {
                    continue;
                }
                const auto rel = patch.position - scene.origin;
                if( offscreen ) {
                    // A large region touching the light volume does not
                    // imply that every building in it is a caster.
                    const float half = std::max( patch.height, fp3d_camera::floor_height ) * .5f;
                    const float radius = std::hypot( patch.width * .5f, patch.depth * .5f, half ) + padding;
                    if( !in_shadow_range( rel.x() + ( patch.width - 1 ) * .5f,
                                          rel.z() * fp3d_camera::floor_height + half,
                                          rel.y() + ( patch.depth - 1 ) * .5f, radius ) ) {
                        continue;
                    }
                }
                const auto emit = [&]( int x0, int z0, int x1, int z1 ) {
                    if( x0 >= x1 || z0 >= z1 ) {
                        return;
                    }
                    const float width = x1 - x0;
                    const float depth = z1 - z0;
                    const float x = ( x0 + x1 - 1 ) * .5f;
                    const float z = ( z0 + z1 - 1 ) * .5f;
                    const float y = rel.z() * fp3d_camera::floor_height;
                    const std::array<float, 4> dirt{ .26f, .32f, .19f, 1.f };
                    if( patch.type == surface::water_shallow || patch.type == surface::water_deep ) {
                        const bool deep = patch.type == surface::water_deep;
                        model_key water{ shape::water, width, depth };
                        water.surface = deep ? reflective_surface::water_deep : reflective_surface::water_shallow;
                        water.water_sky = true;
                        if( iris_water_materials ) {
                            auto [material, inserted] = water_material_ids.try_emplace( { patch.material, deep } );
                            if( inserted ) {
                                material->second = iris_water_materials->resolve(
                                                       fp3d_iris::distant_water_material( patch.material, deep ) );
                            }
                            water.iris_water_material = material->second;
                        }
                        const float water_y = rel.z() * fp3d_camera::floor_height + fp3d_scene::water_surface_height;
                        const float bed_depth = deep ? deep_water_depth : shallow_water_depth;
                        model_key bed{ shape::landscape_ground, width, depth };
                        if( deep ) {
                            // Like near Iris water, deep DH water leaves depth open
                            // unless the world provides actual bottom geometry.
                            bed.shore = model_key::shore_geometry::native_fill;
                            result.has_iris_shore_geometry |= iris_water_materials != nullptr;
                        }
                        append( bed, dirt_id, x, water_y - bed_depth, z, dirt );
                        append( water, patch.material, x, water_y, z, { .16f, .3f, .37f, 1.f } );
                    } else if( patch.type == surface::building ) {
                        model_key building{ region.lod <= 2 ? shape::landscape_facade_tiled :
                                            shape::landscape_facade, width, depth, patch.height };
                        building.fence_links = patch.hidden_sides;
                        if( z0 != rel.y() ) { building.fence_links &= ~1u; }
                        if( x1 != rel.x() + patch.width ) { building.fence_links &= ~2u; }
                        if( z1 != rel.y() + patch.depth ) { building.fence_links &= ~4u; }
                        if( x0 != rel.x() ) { building.fence_links &= ~8u; }
                        append( building, patch.material, x, y, z, { .53f, .49f, .43f, 1.f }, region.lod >= 3 );
                        if( !patch.roof.empty() ) {
                            append( { shape::landscape_ground, width, depth }, patch.roof,
                                    x, y + patch.height, z, { .38f, .37f, .36f, 1.f }, region.lod >= 3, true );
                        }
                    } else if( patch.type == surface::tower ) {
                        append( { shape::radio_tower }, no_id, x, y, z, { 1.f, 1.f, 1.f, 1.f } );
                    } else if( patch.type == surface::canopy && region.lod <= 2 ) {
                        const float size = std::clamp( static_cast<float>( std::min( patch.width, patch.depth ) ),
                                                       1.4f, 3.f );
                        const auto grid_start = fp3d_horizons::first_canopy_coordinate;
                        const bool has_grid_point =
                            grid_start( patch.position.x() ) < patch.position.x() + patch.width &&
                            grid_start( patch.position.y() ) < patch.position.y() + patch.depth;
                        if( !has_grid_point ) {
                            // Keep isolated trees at the center of the original patch.
                            const float tree_x = rel.x() + ( patch.width - 1 ) * .5f;
                            const float tree_z = rel.y() + ( patch.depth - 1 ) * .5f;
                            if( tree_x >= x0 && tree_z >= z0 && tree_x < x1 && tree_z < z1 ) {
                                append( { shape::plant, size }, patch.material, tree_x, y, tree_z, dirt );
                            }
                        } else {
                            // Clipping may reveal or hide trees, but must not move them.
                            const int begin_x = grid_start( scene.origin.x() + x0 ) - scene.origin.x();
                            const int begin_z = grid_start( scene.origin.y() + z0 ) - scene.origin.y();
                            for( int py = begin_z; py < z1; py += fp3d_horizons::canopy_stride ) {
                                for( int px = begin_x; px < x1; px += fp3d_horizons::canopy_stride ) {
                                    append( { shape::plant, size }, patch.material, px, y, py, dirt );
                                }
                            }
                        }
                    } else if( patch.type == surface::canopy ) {
                        append( { shape::landscape_facade, width, depth, 2.5f }, no_id,
                                x, y, z, { .16f, .24f, .11f, 1.f } );
                        append( { shape::landscape_ground, width, depth }, patch.material,
                                x, y + 2.5f, z, { .20f, .34f, .14f, 1.f }, false, true );
                    } else {
                        append( { shape::landscape_ground, width, depth }, patch.material, x,
                                y + patch.height, z, dirt, patch.width > 4 || patch.depth > 4 );
                    }
                };
                if( !needs_clip ) {
                    emit( rel.x(), rel.y(), rel.x() + patch.width, rel.y() + patch.depth );
                    continue;
                }
                for( const auto &piece : fp3d_horizons::clip_to_distant_terrain( patch, near_terrain ) ) {
                    const auto from = piece.p_min - scene.origin.xy();
                    const auto to = piece.p_max - scene.origin.xy();
                    emit( from.x(), from.y(), to.x(), to.y() );
                }
            }
        };
        for( const auto &visible : horizons ) {
            emit_region( visible, *visible.data, false );
            if( const auto *previous = visible.previous() ) {
                emit_region( visible, *previous, true );
            }
        }
    }

    timing.stage( "gpu_prepare_model_groups" );
    if( cache ) {
        cache->model_meshes.set_atlas_layout( result.material_revision, atlas_slots );
        cache->resident_models.set_atlas_layout( result.material_revision, iris_opaque ? fp3d_materials::terrain_atlas_slot_count() : atlas_slots, iris_opaque );
    }
    // Encode static instances against a stable 3D map origin. Horizontal
    // anchors bound the coordinates; the vertical anchor is world floor zero.
    // Camera transforms, picking and shader lighting remain scene-relative.
    constexpr int anchor_width = 128;
    const auto shift = []( int coordinate ) {
        const int remainder = coordinate % anchor_width;
        return -static_cast<float>( remainder < 0 ? remainder + anchor_width : remainder );
    };
    const float initial_world_height = scene.origin.z() * fp3d_camera::floor_height;
    result.resident_to_scene = { shift( scene.origin.x() ), -initial_world_height,
                                 shift( scene.origin.y() ) };
    if( cache && cache->retain_models_on_gpu ) {
        cache->begin_resident_pages( result.material_revision );
    }
    float scene_height = 0.f;
    float world_height = initial_world_height;
    const auto encode_resident = [&]( fp3d_gpu::mesh_instance instance ) {
        instance.offset[0] -= result.resident_to_scene[0];
        if( instance.offset[1] != scene_height ) {
            scene_height = instance.offset[1];
            // Encode the storey first so rounding a scene-relative height does
            // not change the byte representation of level terrain on stairs.
            const float storey = std::round( scene_height / fp3d_camera::floor_height );
            const float raised = scene_height - storey * fp3d_camera::floor_height;
            world_height = ( storey + scene.origin.z() ) * fp3d_camera::floor_height + raised;
        }
        instance.offset[1] = world_height;
        instance.offset[2] -= result.resident_to_scene[2];
        return instance;
    };
    const auto draw_block = [&]( const fp3d_gpu::mesh_instance &instance ) {
        const auto &offset = instance.offset;
        const auto absolute = scene.origin + tripoint_rel_ms( static_cast<int>( std::floor( offset[0] ) ),
                              static_cast<int>( std::floor( offset[2] ) ),
                              static_cast<int>( std::lround( offset[1] / fp3d_camera::floor_height ) ) );
        if( cache && cache->coarse_iris_pages ) {
            const auto coarse = []( int value ) {
                constexpr int width = 16;
                return value / width - ( value % width < 0 );
            };
            return tripoint_abs_ms( coarse( absolute.x() ), coarse( absolute.y() ), absolute.z() );
        }
        return terrain_index::shore_cache::block_of( absolute );
    };
    bool has_resident = false;
    const bool retain_pages = cache && ( !cache->stable_iris_ranges || iris_opaque );
    const std::size_t reserved_instances = retain_pages ? cache->resident_pages.capacity() : 0;
    const std::size_t resident_limit = resident_instance_buffer_limit / sizeof( fp3d_gpu::mesh_instance ) -
                                       reserved_instances;
    // Both visible and shadow-only draws reference the same physical mesh.
    // Shader routing and camera state belong to the batch, not the GPU key.
    const auto prepare_mesh = [&]( const model_key &model, const instance_group &group ) {
        auto geometry_model = model;
        geometry_model.wall_camera_safe = false;
        geometry_model.open_structure = false;
        geometry_model.iris_terrain_material.reset();
        geometry_model.iris_terrain_solid = false;
        geometry_model.iris_water_material.reset();
        geometry_model.iris_glass_material.reset();
        geometry_model.shore = model_key::shore_geometry::shared;
        geometry_model.iris_overhead_occluded = false;
        geometry_model.iris_plant_exposed = false;
        geometry_model.iris_landscape_exterior = false;
        geometry_model.iris_distant_flat_surface = false;
        geometry_model.horizons = false;
        geometry_model.dh_material = 0;
        geometry_model.native_transparent_water = false;
        bool generated = false;
        const auto build = [&]( fp3d_geometry::mesh &mesh ) {
            generated = true;
            emit_model( geometry_model, mesh );
        };
        // Static structure meshes remain resident across both passes.
        // Intrinsically transparent effects retain their dynamic geometry.
        const bool retain = cache && cache->retain_models_on_gpu && !model.blueprint &&
                            !translucent_model( model ) &&
                            group.size() <= resident_limit - result.resident_instances.size();
        std::optional<fp3d_geometry::mesh> overflow;
        const auto resident = retain ? cache->resident_models.retain( geometry_model, build,
                                         &overflow ) : std::nullopt;
        auto &instance_stream = resident ? result.resident_instances : result.instances;
        batch draw{ static_cast<Uint32>( result.geometry.indices.size() ), 0,
                    static_cast<Uint32>( instance_stream.size() ), static_cast<Uint32>( group.size() ) };
        if( resident ) {
            draw.first_index = resident->first;
            draw.index_count = resident->count;
            draw.resident = true;
            has_resident |= draw.index_count != 0;
        } else {
            if( cache ) {
                cache->model_meshes.append( geometry_model, result.geometry, [&]( fp3d_geometry::mesh &mesh ) {
                    if( overflow ) {
                        mesh = std::move( *overflow );
                    } else {
                        build( mesh );
                    }
                } );
            } else {
                build( result.geometry );
            }
            draw.index_count = static_cast<Uint32>( result.geometry.indices.size() ) - draw.first_index;
        }
        // A resident rejection followed by a CPU fallback is still one
        // group request. Count a hit only if neither path generated a mesh.
        if( cache ) {
            if( generated ) {
                ++result.model_cache_misses;
            } else {
                ++result.model_cache_hits;
            }
        }
        return draw;
    };
    const auto append_instances = [&]( const batch &draw, const instance_group &group ) {
        if( draw.resident ) {
            std::transform( group.begin(), group.end(), std::back_inserter( result.resident_instances ),
                            encode_resident );
        } else {
            result.instances.insert( result.instances.end(), group.begin(), group.end() );
        }
    };
    size_t split_pages = 0;
    for( const auto &[model, group] : groups ) {
        if( group.empty() ) {
            continue;
        }
        batch draw = prepare_mesh( model, group );
        if( !draw.index_count ) {
            continue;
        }
        auto &instance_stream = draw.resident ? result.resident_instances : result.instances;
        const bool fade = model.open_structure && open_structure_opacity < 1.f;
        draw.iris_glass_material = model.iris_glass_material;
        using C = fp3d_iris::material_class;
        if( model.blueprint ) {
            draw.material_class = C::presentation;
        } else if( model.type == shape::kiln_fire ||
                   ( model.type == shape::furniture_light_head && model.param_x == 1.f ) ) {
            draw.material_class = C::emissive;
        } else if( model.iris_glass_material || model.type == shape::furniture_glass ||
                   model.type == shape::barrier_pane ) {
            draw.material_class = C::glass;
        } else if( model.type == shape::water ) {
            draw.material_class = C::water;
        } else if( translucent_model( model ) || fade ) {
            draw.material_class = C::translucent;
        }
        draw.iris_plant_exposed = model.iris_plant_exposed;
        draw.iris_plant_height = model.plant_art.empty() ? 0.f : model.param_x;
        draw.iris_landscape_exterior = model.iris_landscape_exterior;
        draw.iris_distant_flat_surface = model.iris_distant_flat_surface;
        // Keep detailed foliage on the loaded map in the sun map. Far scenery
        // can still cast coarse canopy and building silhouettes.
        draw.distant_foliage = model.iris_landscape_exterior && model.type == shape::plant;
        draw.horizons = model.horizons;
        draw.dh_material = model.dh_material;
        draw.clear_glass = model.clear_glass && translucent_model( model );
        const bool terrain_model = model.type == shape::floor || model.type == shape::open_wall ||
                                   model.type == shape::capped_wall;
        draw.actor_roof_occluder = !model.blueprint &&
                                  ( model.type == shape::floor || model.type == shape::ceiling ||
                                    model.type == shape::ramp );
        if( fade ) {
            if( draw.resident ) {
                result.resident_instance_count += group.size();
            }
            if( !translucent_model( model ) ) {
                auto shadow = draw;
                shadow.iris_terrain_material = model.iris_terrain_material;
                shadow.iris_terrain_solid = model.iris_terrain_solid;
                result.shadow_only_batches.push_back( shadow );
            }
            const bool slab = model.type == shape::floor || model.type == shape::ceiling;
            for( auto instance : group ) {
                draw.first_instance = static_cast<Uint32>( instance_stream.size() );
                draw.instance_count = 1;
                draw.actor_roof_occluder &= open_structure_opacity > 0.f;
                sorted_blends.push_back( {
                    blend_depth( instance, slab ? 0.f : fp3d_camera::floor_height * .5f ), draw
                } );
                instance.tint[3] *= open_structure_opacity;
                if( instance.offset[3] == 0.f || instance.offset[3] == 1.f ) {
                    // Cut out the texture's own holes before applying
                    // the instance opacity. Keep the original lighting.
                    instance.offset[3] = instance.offset[3] == 0.f ?
                                         fp3d_gpu::faded_texture_material : fp3d_gpu::faded_solid_material;
                }
                instance_stream.push_back( draw.resident ? encode_resident( instance ) : instance );
            }
            continue;
        }
        auto &queue = model.blueprint ? blueprint_models :
                      translucent_model( model ) ? translucent_models : result.batches;
        const auto emit_batch = [&]( const batch &part ) {
            if( model.horizons ) {
                ++result.horizons.batches;
                result.horizons.instances += part.instance_count;
                result.horizons.triangles += ( part.index_count / 3 ) * part.instance_count;
            }
            queue.push_back( part );
            queue.back().iris_water = model.type == shape::water &&
                                      model.surface != reflective_surface::none && !model.blueprint &&
                                      ( !iris_water_materials || model.iris_water_material );
            queue.back().shore = model.shore;
            queue.back().iris_terrain_material = model.iris_terrain_material;
            queue.back().iris_terrain_solid = model.iris_terrain_solid;
            queue.back().iris_overhead_occluded = model.iris_overhead_occluded;
            // Furniture occupies a light-transmitting cell. Use its own light
            // on every face. A wall's upward sample would reach through the
            // ceiling to the sunlit roof, even in a sealed room.
            queue.back().iris_slab_face_light = model.type == shape::floor || model.type == shape::ceiling;
            queue.back().iris_wall_face_light = model.type == shape::open_wall ||
                    model.type == shape::capped_wall || model.type == shape::window ||
                    model.type == shape::door ||
                    model.type == shape::built_terrain || model.type == shape::obstacle ||
                    model.type == shape::fence || model.type == shape::chain_gate ||
                    model.type == shape::glass_barrier ||
                    model.type == shape::radio_tower || model.type == shape::stairs;
            if( iris_basic && model.type == shape::furniture && !model.blueprint ) {
                queue.back().iris_basic = std::all_of( group.begin(), group.end(), []( const auto &instance ) {
                    return ( instance.offset[3] == 1.f || instance.offset[3] == 2.f ) && instance.tint[3] == 1.f;
                } );
            }
            if( model.type == shape::furniture || model.type == shape::furniture_glass ||
                model.type == shape::furniture_light_head || model.type == shape::kiln_fire ) {
                queue.back().shadow_caster = iris_caster::block;
                if( model.type == shape::furniture || model.type == shape::furniture_light_head ) {
                    queue.back().iris_model_id = model.iris_terrain_material;
                }
            }
            if( model.surface != reflective_surface::none ) {
                const bool water = model.type == shape::water;
                const float roughness = water ? .13f : model.surface == reflective_surface::concrete ? .69f : .48f;
                const float optical_depth = water ?
                                            ( model.surface == reflective_surface::water_deep ?
                                              deep_water_depth : shallow_water_depth ) : 0.f;
                result.reflective_batches.push_back( { part,
                    { water ? 1.f : wetness, roughness, model.water_sky ? 1.f : 0.f, optical_depth },
                    model.surface, {}, model.iris_water_material
                } );
            }
        };
        if( draw.resident ) {
            result.resident_instance_count += group.size();
            const auto slot_size = cache->resident_pages.slot_size();
            // Keep the whole terrain draw together. A changing count can use
            // spare slots without moving the batches that follow this one.
            if( cache->stable_iris_ranges && retain_pages && terrain_model &&
                !model.open_structure && !model.horizons && group.size() > slot_size ) {
                if( const auto range = cache->resident_pages.write( { std::nullopt, model }, group,
                        encode_resident ) ) {
                    draw.first_instance = *range;
                    draw.paged_instances = true;
                    emit_batch( draw );
                    continue;
                }
            }
            const bool split_terrain = terrain_model && ( cache->split_terrain_instances ||
                                       ( cache->coarse_iris_pages && iris_opaque && model.iris_terrain_solid ) );
            if( retain_pages && ( split_terrain || model.horizons ) &&
                !model.open_structure &&
                split_pages < terrain_index::split_page_budget &&
                group.size() > slot_size ) {
                std::map<tripoint_abs_ms, instance_group> blocks;
                auto current_block = blocks.end();
                for( const auto &item : group ) {
                    const auto key = draw_block( item );
                    if( current_block == blocks.end() || current_block->first != key ) {
                        current_block = blocks.try_emplace( key ).first;
                    }
                    current_block->second.push_back( item );
                }
                for( const auto &[block, items] : blocks ) {
                    const auto page = split_pages < terrain_index::split_page_budget ?
                                      cache->resident_pages.write( { block, model }, items, encode_resident ) :
                                      std::nullopt;
                    if( page ) {
                        batch part = draw;
                        part.first_instance = *page;
                        part.instance_count = static_cast<Uint32>( items.size() );
                        part.paged_instances = true;
                        emit_batch( part );
                        ++split_pages;
                    } else {
                        std::transform( items.begin(), items.end(), std::back_inserter( instance_stream ),
                                        encode_resident );
                    }
                }
                draw.instance_count = static_cast<Uint32>( instance_stream.size() ) - draw.first_instance;
                if( draw.instance_count ) {
                    emit_batch( draw );
                }
                continue;
            }
            const bool can_page = retain_pages && ( terrain_model || model.horizons ) && !model.open_structure &&
                                  group.size() <= slot_size;
            if( can_page ) {
                const auto block = draw_block( group.front() );
                if( std::all_of( group.begin() + 1, group.end(), [&]( const auto &item ) {
                return draw_block( item ) == block;
                } ) ) {
                    if( const auto page = cache->resident_pages.write( { block, model }, group, encode_resident ) ) {
                        draw.first_instance = *page;
                        draw.paged_instances = true;
                    }
                }
            }
        }
        emit_batch( draw );
        if( !draw.paged_instances ) {
            append_instances( draw, group );
        }
    }
    // Keep camera-hidden geometry in the original material's shadow pass.
    // Cut roofs use the dedicated solid occluder. Append both before taking
    // the resident snapshot so they receive the same page prefix exactly once.
    const auto append_casters = [&]( const terrain_index::instance_group_map &casters, bool cut ) {
        for( const auto &[model, instances] : casters ) {
            if( instances.empty() ) {
                continue;
            }
            batch draw = prepare_mesh( model, instances );
            if( !draw.index_count ) {
                continue;
            }
            draw.shadow_caster = iris_caster::terrain;
            draw.iris_terrain_solid = cut || model.iris_terrain_solid;
            if( !cut ) {
                draw.iris_terrain_material = model.iris_terrain_material;
                draw.shore = model.shore;
                draw.distant_foliage = model.iris_landscape_exterior && model.type == shape::plant;
                draw.horizons = model.horizons;
            }
            if( draw.resident ) {
                result.resident_instance_count += instances.size();
            }
            result.shadow_only_batches.push_back( draw );
            append_instances( draw, instances );
        }
    };
    append_casters( camera_hidden_casters, false );
    append_casters( cutaway_occluders, true );
    if( has_resident ) {
        result.resident_geometry = cache->resident_models.geometry();
        if( retain_pages && !cache->resident_pages.data().empty() ) {
            result.resident_pages = cache->resident_pages.snapshot();
            result.resident_page_revision = cache->resident_pages.snapshot_revision();
            const auto prefix = static_cast<Uint32>( result.resident_pages->size() );
            const auto add_prefix = [prefix]( batch &draw ) {
                if( draw.resident && !draw.paged_instances ) {
                    draw.first_instance += prefix;
                }
            };
            for( auto &draw : result.batches ) {
                add_prefix( draw );
            }
            for( auto &draw : result.reflective_batches ) {
                add_prefix( draw.draws );
            }
            for( auto &draw : result.shadow_only_batches ) {
                add_prefix( draw );
            }
            for( auto &part : sorted_blends ) {
                add_prefix( part.draw );
            }
        }
    }
    timing.stage( "gpu_prepare_dynamic_geometry" );
    std::unordered_set<tripoint_abs_ms> fading_vehicles;
    if( overhead && open_structure_opacity < 1.f ) {
        const auto on_open_structure = [&]( const tripoint_abs_ms &position ) {
            const auto *tile = known_cell( position );
            return tile && tile->open_structure_above;
        };
        for( const auto &vehicle : scene.vehicles ) {
            if( vehicle.origin.z() > scene.origin.z() &&
                ( on_open_structure( vehicle.origin ) ||
                  std::any_of( vehicle.parts.begin(), vehicle.parts.end(), [&]( const auto &part ) {
                      return on_open_structure( part.native_position );
                  } ) ) ) {
                fading_vehicles.insert( vehicle.origin );
            }
        }
    }
    const bool early_native_entities = native_coverage && cache && cache->early_camera_culling &&
                                       !occlusion_disabled && include_landscape &&
                                       ( overhead || !scene.camera_cutaway ) && scene.camera_geometry &&
                                       !blueprint && !pickup && !target_outline;
    const auto bounds_can_skip = [&]( const fp3d_vehicle::gpu_body_bounds &bounds, bool test_frustum,
                                      bool test_coverage = true ) {
        std::array<float, 3> center{};
        std::array<float, 3> half{};
        for( size_t axis = 0; axis < center.size(); ++axis ) {
            center[axis] = ( bounds.min[axis] + bounds.max[axis] ) * .5f;
            half[axis] = ( bounds.max[axis] - bounds.min[axis] ) * .5f;
        }
        const float radius = std::hypot( half[0], half[1], half[2] );
        if( !std::isfinite( radius ) || in_shadow_range( center[0], center[1], center[2], radius ) ) {
            return false;
        }
        return ( test_frustum && !fp3d_gpu_camera_math::sphere_intersects_clip( *camera, center,
                 radius, .01f, .01f ) ) ||
               ( test_coverage && blockers && coverage->hides( bounds.min, bounds.max ) );
    };
    std::vector<fp3d_geometry::draw_range> vehicle_ranges;
    std::vector<fp3d_vehicle::gpu_vehicle_draw_group> vehicle_groups;
    const bool early_body = early_native_entities && ( !overhead || fading_vehicles.empty() );
    fp3d_vehicle::gpu_body_visibility::visibility_test skip_body;
    if( early_body ) {
        // The overhead native vehicle pass can keep enclosed bodies visible.
        // Preserve that presentation and only trim off-screen cars there.
        skip_body = [&]( const auto &bounds ) { return bounds_can_skip( bounds, true, !overhead ); };
    }
    result.vehicle_geometry = fp3d_vehicle::append_gpu_vehicle_geometry( scene, pose, result.camera,
                              width, height, result.geometry, vehicle_ranges,
                              pickup && pickup->type == pickup_kind::vehicle ? &pickup->tile : nullptr,
                              iris_entities || iris_basic || ( overhead && open_structure_opacity < 1.f ) ?
                              &vehicle_groups : nullptr, static_cast<std::uint64_t>( now ), rider_visual,
                               early_body ? &cache->body_visibility : nullptr, skip_body );
    const int vehicle_id = iris_entities && !vehicle_ranges.empty()
                           ? iris_entities->resolve( { "cdda:vehicle", "", {} } ).value_or( -1 ) : -1;
    const int rail_vehicle_id = iris_entities && !vehicle_ranges.empty()
                                ? iris_entities->resolve( { "cdda:rail_vehicle", "minecraft:minecart", {} } )
                                .value_or( vehicle_id ) : vehicle_id;
    // Vehicle geometry is baked into scene coordinates. Sample each mesh
    // range instead of pinning every range to the vehicle's anchor tile.
    const auto vehicle_receiver = [&]( const fp3d_geometry::draw_range &range, const tripoint_abs_ms &fallback ) {
        const size_t end = static_cast<size_t>( range.first_index ) + range.index_count;
        if( !range.index_count || end > result.geometry.indices.size() ) {
            return fallback;
        }
        float lo_x = std::numeric_limits<float>::max();
        float lo_z = lo_x;
        float hi_x = -lo_x;
        float hi_z = hi_x;
        for( size_t i = range.first_index; i < end; ++i ) {
            const auto &point = result.geometry.vertices[result.geometry.indices[i]].position;
            lo_x = std::min( lo_x, point[0] );
            hi_x = std::max( hi_x, point[0] );
            lo_z = std::min( lo_z, point[2] );
            hi_z = std::max( hi_z, point[2] );
        }
        // Height within a cabin does not imply crossing an opaque storey.
        return tripoint_abs_ms( scene.origin.x() + static_cast<int>( std::floor( ( lo_x + hi_x ) * .5f ) ),
                                scene.origin.y() + static_cast<int>( std::floor( ( lo_z + hi_z ) * .5f ) ),
                                fallback.z() );
    };
    struct sampled_vehicle_range {
        fp3d_geometry::draw_range draw;
        size_t group;
        std::optional<tripoint_abs_ms> receiver;
    };
    std::vector<sampled_vehicle_range> sampled_vehicle_ranges;
    sampled_vehicle_ranges.reserve( vehicle_ranges.size() );
    size_t group = 0;
    for( size_t index = 0; index < vehicle_ranges.size(); ++index ) {
        const auto &range = vehicle_ranges[index];
        while( group + 1 < vehicle_groups.size() && vehicle_groups[group + 1].first_range <= index ) {
            ++group;
        }
        const bool needs_receiver = !vehicle_groups.empty() && !range.unlit && !range.highlighted &&
                                    ( ( iris_entities && ( range.textured || ( !iris_basic && solid_texel ) ) ) ||
                                      ( iris_basic && !range.textured ) );
        if( !needs_receiver ) {
            sampled_vehicle_ranges.push_back( { range, group, std::nullopt } );
            continue;
        }
        const auto &anchor = vehicle_groups[group].origin;
        const bool fade = ( overhead && open_structure_opacity < 1.f && range.actor_roof_occluder &&
                            anchor.z() == scene.origin.z() ) || fading_vehicles.count( anchor );
        if( !fade ) {
            const auto spans = fp3d_iris::partition_receiver_triangles( result.geometry, range.first_index,
                               range.index_count );
            if( spans.size > 1 ) {
                for( size_t i = 0; i < spans.size; ++i ) {
                    const auto &span = spans.spans[i];
                    auto draw = range;
                    draw.first_index = span.first_index;
                    draw.index_count = span.index_count;
                    const tripoint_abs_ms receiver( scene.origin.x() + span.column[0],
                                                    scene.origin.y() + span.column[1], anchor.z() );
                    sampled_vehicle_ranges.push_back( { draw, group, receiver } );
                }
                continue;
            }
            if( spans.size == 1 ) {
                const auto &column = spans.spans[0].column;
                const tripoint_abs_ms receiver( scene.origin.x() + column[0],
                                                scene.origin.y() + column[1], anchor.z() );
                sampled_vehicle_ranges.push_back( { range, group, receiver } );
                continue;
            }
        }
        sampled_vehicle_ranges.push_back( { range, group, vehicle_receiver( range, anchor ) } );
    }
    std::map<std::pair<float, std::optional<tripoint_abs_ms>>, Uint32> vehicle_materials;
    std::map<std::pair<float, float>, Uint32> faded_vehicle_materials;
    for( const auto &sampled : sampled_vehicle_ranges ) {
        const auto &range = sampled.draw;
        const size_t vehicle_group = sampled.group;
        const float mode = range.highlighted ?
                           ( range.textured ? fp3d_gpu::pickup_texture_material : fp3d_gpu::pickup_model_material ) :
                           range.textured ? -range.alpha_cutoff.value_or( .5f ) :
                           range.unlit ? 2.f : 1.f;
        const bool uses_entity = iris_entities && ( range.textured || ( !iris_basic && solid_texel ) ) &&
                                 !range.unlit && !range.highlighted;
        const bool uses_paint = iris_basic && !range.textured && !range.unlit && !range.highlighted;
        const auto &origin = sampled.receiver;
        const auto [instance, inserted] = vehicle_materials.emplace( std::make_pair( mode, origin ),
                                          result.instances.size() );
        if( inserted ) {
            fp3d_gpu::mesh_instance material;
            material.offset[3] = mode;
            if( uses_entity && !range.textured ) {
                set_solid_texel( material );
            }
            result.instances.push_back( material );
            if( origin ) {
                result.iris_vehicle_instances.emplace( instance->second,
                prepared_world::iris_vehicle_instance{ *origin, range.alpha_cutoff.value_or( .5f ) } );
            }
        }
        batch draw{ range.first_index, range.index_count, instance->second, 1 };
        draw.shadow_caster = iris_caster::entity;
        draw.iris_basic = uses_paint;
        draw.material_class = range.highlighted ? fp3d_iris::material_class::presentation :
                              range.unlit ? fp3d_iris::material_class::emissive :
                              range.textured ? fp3d_iris::material_class::cutout :
                              fp3d_iris::material_class::opaque;
        draw.actor_roof_occluder = range.actor_roof_occluder;
        if( uses_entity ) {
            draw.iris_model_id = vehicle_groups[vehicle_group].rail_vehicle ? rail_vehicle_id : vehicle_id;
        }
        // Same-storey roofs are an independent cutaway surface; other parts stay solid.
        const bool fade_roof = overhead && open_structure_opacity < 1.f &&
                               range.actor_roof_occluder && !vehicle_groups.empty() &&
                               vehicle_groups[vehicle_group].origin.z() == scene.origin.z();
        const bool fade_vehicle = !vehicle_groups.empty() &&
                                  fading_vehicles.count( vehicle_groups[vehicle_group].origin );
        if( !fade_roof && !fade_vehicle ) {
            result.batches.push_back( draw );
            continue;
        }

        // Use the regular material for native and Iris shadow casting. The
        // color pass uses the same mesh and a separate translucent instance.
        result.shadow_only_batches.push_back( draw );
        // Vehicle roofs use the entire opacity range, unlike open buildings.
        // At the near endpoint omit the color/depth draw altogether, while
        // preserving the real roof as a shadow caster.
        const bool roof_cutaway = range.actor_roof_occluder;
        const float opacity = roof_cutaway ?
                              std::clamp( ( open_structure_opacity - ( 1.f - .9f ) ) / .9f, 0.f, 1.f ) :
                              open_structure_opacity;
        if( opacity <= 0.f ) {
            continue;
        }
        const float fade_mode = range.highlighted || range.unlit ? mode : range.textured ?
                                fp3d_gpu::faded_texture_cutout( range.alpha_cutoff.value_or( .5f ) ) :
                                fp3d_gpu::faded_solid_material;
        const auto [faded, new_material] = faded_vehicle_materials.emplace( std::make_pair( fade_mode, opacity ),
                                           result.instances.size() );
        if( new_material ) {
            fp3d_gpu::mesh_instance material;
            material.offset[3] = fade_mode;
            material.tint[3] = opacity;
            result.instances.push_back( material );
        }
        float depth = 0.f;
        for( Uint32 i = range.first_index; i < range.first_index + range.index_count; ++i ) {
            const auto &p = result.geometry.vertices[result.geometry.indices[i]].position;
            depth += result.camera.transform( p[0], p[1], p[2] )[3];
        }
        sorted_blends.push_back( { depth / range.index_count,
                                   { range.first_index, range.index_count, faded->second, 1 } } );
        sorted_blends.back().draw.material_class = fp3d_iris::material_class::translucent;
        // A faded roof must not write an opaque actor replay mask.
        sorted_blends.back().draw.actor_roof_occluder = range.actor_roof_occluder &&
                !fade_roof && open_structure_opacity > 0.f;
    }
    // Keep the snapshot's order for coincident depth-tested cutouts.
    const auto &sprite_view = world_view;
    const std::array<float, 3> right{ sprite_view.right_x(), 0.f, sprite_view.right_z() };
    const std::array<float, 3> camera_up{ sprite_view.up_x(), sprite_view.up_y(), sprite_view.up_z() };
    const std::array<float, 3> up = overhead ? camera_up : std::array<float, 3>{ 0.f, 1.f, 0.f };
    const size_t first_sprite_batch = result.batches.size();
    enum class sprite_plane { world, actor, badge };
    std::map<std::tuple<bool, sprite_plane, float, float, float, float, float, float, float, int, int, bool>,
        Uint32> sprite_meshes;
    std::unordered_map<Uint32, Uint32> animated_counts;
    const auto sprite_count = [&]( Uint32 index ) -> Uint32 {
        const auto entry = animated_counts.find( index );
        return entry == animated_counts.end() ? 6 : entry->second;
    };
    int growth_serial = 0;
    const auto sprite_mesh = [&]( bool bedding, fp3d_materials::sprite_quad quad,
                                  sprite_plane plane = sprite_plane::world,
                                  const fp3d_sprite_walk::transform &stride = {}, int variant = 0, int step = -1,
                                  bool mirror = false, const fp3d_evolution::layer *growth = nullptr ) {
        if( bedding ) {
            quad = {};
        }
        const auto [mesh, inserted] = sprite_meshes.emplace(
                                          std::make_tuple( bedding, plane, quad.left, quad.right, quad.bottom, quad.top,
                                                  stride.sine, stride.dx, stride.dy,
                                                  variant, growth ? -2 - growth_serial++ : step, mirror ),
                                          result.geometry.indices.size() );
        if( inserted ) {
            using namespace fp3d_geometry;
            std::vector<draw_range> ranges;
            primitive_mesh_sink sprite( result.geometry, ranges );
            sprite.begin( primitive::quads );
            if( plane == sprite_plane::actor ) {
                // Shadow taps must follow the actual receiver plane. A floor normal
                // makes an upright sprite sample its own shadow in moving bands.
                // right and up are orthonormal, including in the overhead view.
                sprite.normal( -right[2] * up[1], right[2] * up[0] - right[0] * up[2],
                               right[0] * up[1] );
            } else {
                sprite.normal( 0, 1, 0 );
            }
            if( bedding ) {
                const size_t first = result.geometry.vertices.size();
                floor_face( sprite, 0, 0, bedding_lift, *unit_uv, .5f );
                for( size_t i = first; i < result.geometry.vertices.size(); ++i ) {
                    auto &vertex = result.geometry.vertices[i];
                    vertex.position[0] *= 2.f * bedding_half_width;
                    vertex.position[2] *= 2.f * bedding_half_depth;
                }
            } else {
                const auto corner = [&]( float u, float v, float side, float rise ) {
                    const auto p = billboard_position( {}, right, plane == sprite_plane::badge ? camera_up : up,
                                                       side, rise );
                    sprite.texcoord( u, v );
                    sprite.point( p[0], p[1], p[2] );
                };
                if( growth ) {
                    growth->mesh( mirror, [&]( float u, float v, float x, float y ) {
                        corner( u, v, quad.left + x * ( quad.right - quad.left ),
                                quad.top - y * ( quad.top - quad.bottom ) );
                    } );
                } else if( step >= 0 ) {
                    const bool trim = variant < fp3d_creature_walk::first_ultica ||
                                      fp3d_snapshot::fitted_monster_height(
                                          fp3d_creature_walk::movement_body( variant ).id ) == 0.f;
                    fp3d_creature_walk::movement_mesh( variant, step, mirror, true,
                    [&]( float u, float v, float x, float y ) {
                        corner( u, v, quad.left + x * ( quad.right - quad.left ),
                                quad.top - y * ( quad.top - quad.bottom ) );
                    }, trim );
                } else {
                    const auto emit = [&]( float u, float v, float side, float rise ) {
                        const auto vertex = stride.project( side, rise );
                        corner( u, v, vertex.x, vertex.y );
                    };
                    emit( 0, 1, quad.left, quad.bottom );
                    emit( 1, 1, quad.right, quad.bottom );
                    emit( 1, 0, quad.right, quad.top );
                    emit( 0, 0, quad.left, quad.top );
                }
            }
            sprite.end();
            if( step >= 0 ) {
                animated_counts.emplace( mesh->second, result.geometry.indices.size() - mesh->second );
            }
        }

        return mesh->second;
    };
    using sprite_draw = std::pair<Uint32, fp3d_gpu::mesh_instance>;
    std::vector<sprite_draw> badges;
    const auto add_priority_actor = [&]( std::vector<batch> &queue, Uint32 index,
                                        const fp3d_gpu::mesh_instance &instance ) {
        const auto first = static_cast<Uint32>( result.instances.size() );
        result.instances.push_back( instance );
        queue.push_back( { index, sprite_count( index ), first, 1 } );
    };
    const auto append_sprite = [&]( Uint32 index, const fp3d_gpu::mesh_instance &instance,
                                    size_t first_batch, iris_caster caster = iris_caster::unclassified,
                                    std::optional<int> model_id = {}, int item_id = -1,
                                    std::optional<int> terrain_material = {},
                                    std::optional<fp3d_iris::material_class> material_class = {},
                                    bool player_shadow = false, bool shadow_only = false ) {
        auto &queue = shadow_only ? result.shadow_only_batches : result.batches;
        const auto first_instance = static_cast<Uint32>( result.instances.size() );
        result.instances.push_back( instance );
        const bool solid = terrain_material && instance.offset[3] == 1.f;
        if( queue.size() > ( shadow_only ? 0 : first_batch ) && queue.back().first_index == index &&
            queue.back().first_instance + queue.back().instance_count == first_instance &&
            queue.back().shadow_caster == caster && queue.back().iris_player_shadow == player_shadow &&
            queue.back().iris_model_id == model_id && queue.back().iris_item_id == item_id &&
            queue.back().iris_terrain_material == terrain_material && queue.back().iris_terrain_solid == solid &&
            queue.back().material_class == material_class ) {
            ++queue.back().instance_count;
        } else {
            queue.push_back( { index, sprite_count( index ), first_instance, 1 } );
            auto &draw = queue.back();
            draw.shadow_caster = caster;
            draw.iris_player_shadow = player_shadow;
            draw.iris_model_id = model_id;
            draw.iris_item_id = item_id;
            draw.iris_terrain_material = terrain_material;
            draw.iris_terrain_solid = solid;
            draw.material_class = material_class;
        }
    };
    if( sprite_walk ) {
        sprite_walk->begin_frame();
    }
    std::unordered_set<tripoint_abs_ms> storage_items;
    std::unordered_map<std::string, Uint32> stone_meshes;
    const auto hit_time = fp3d_monster_hit::clock::now();
    fp3d_monster_hit::begin_frame( hit_time );
    const auto &hits = fp3d_monster_hit::active;
    const auto hit_icon = hits.empty() && fp3d_player_hit::flashes.empty() ? std::nullopt :
                          fp3d_materials::lookup_gpu( "$status:animation_hit" );
    const auto draw_world_sprite = [&]( const fp3d_snapshot::sprite &image, bool highlighted,
                                        bool hit_only = false, const fp3d_evolution::layer *growth = nullptr,
                                        bool underlay = false ) {
        using sprite_kind = fp3d_snapshot::sprite_kind;
        if( image.kind == sprite_kind::field || image.kind == sprite_kind::held_item || image.height <= 0.f ) {
            return;
        }
        const auto rel = image.position - scene.origin;
        const auto wave = fp3d_item_float::sample( image, now );
        const float base = rel.z() * fp3d_camera::floor_height + image.elevation + wave.lift;
        const bool vrm_avatar = image.is_avatar && replace_avatar;
        fp3d_sprite_walk::pose walk;
        if( sprite_walk && image.kind == sprite_kind::character && !vrm_avatar ) {
            if( image.realtime_offset ) {
                // Cached peer scenes can advance the offset without changing image.position.
                const auto &offset = *image.realtime_offset;
                walk = sprite_walk->realtime( image.creature_entity_id, image.position.x() + double( offset[0] ),
                                              image.position.y() + double( offset[1] ), image.position.z(),
                                              walk_time, image.walk_gait );
            } else {
                walk = sprite_walk->update( image.walk_actor, image.position, walk_time, image.walk_gait );
            }
        }
        auto motion = image.realtime_offset.value_or( std::array<float, 2>{ walk.x, walk.y } );
        if( image.kind == fp3d_snapshot::sprite_kind::item ) {
            if( const auto *drag = moving_fixture( image.position ) ) {
                motion = drag->shift;
            }
        }
        const float visual_x = rel.x() + ( image.is_avatar ? avatar_offset.x : motion[0] ) + wave.x;
        const float visual_y = rel.y() + ( image.is_avatar ? avatar_offset.y : motion[1] ) + wave.y;
        // The VRM renderer adds its placement offset separately; keep its base native.
        if( vrm_avatar ) {
            result.vrm_player_position = fp3d_vrm::vec3{ static_cast<float>( rel.x() ),
                base, static_cast<float>( rel.y() ) };
            result.vrm_player_opacity = overhead ? 1.f : avatar_opacity;
            result.vrm_player_visible = overhead || ( external_avatar && avatar_opacity > 0.f );
            if( iris_entities ) {
                result.vrm_has_receiver_columns = true;
                const tripoint_rel_ms x_offset( avatar_offset.x < 0.f ? -1 : 1, 0, 0 );
                const tripoint_rel_ms z_offset( 0, avatar_offset.y < 0.f ? -1 : 1, 0 );
                const std::array<tripoint_abs_ms, 4> columns{
                    image.position, image.position + x_offset, image.position + z_offset,
                    image.position + x_offset + z_offset
                };
                const auto open_column = [&]( const tripoint_abs_ms &position ) {
                    const auto *cell = terrain.cells.get( position );
                    return cell && cell->known == fp3d_snapshot::knowledge::visible &&
                           !fp3d_scene::wall_neighbour( cell ) && cell->kind != kind::closed_door &&
                           cell->kind != kind::damaged_door && cell->kind != kind::obstacle &&
                           cell->kind != kind::fence;
                };
                result.vrm_receiver_weights = fp3d_iris::avatar_receiver_weights( avatar_offset.x,
                                              avatar_offset.y, open_column( columns[1] ),
                                              open_column( columns[2] ), open_column( columns[3] ) );
                for( size_t i = 0; i < columns.size(); ++i ) {
                    if( result.vrm_receiver_weights[i] <= 0.f ) {
                        continue;
                    }
                    auto &column = result.vrm_receivers[i];
                    column.position = columns[i];
                    const auto *body_cell = terrain.cells.get( column.position );
                    const auto *above = terrain.cells.get( column.position + tripoint_rel_ms::above );
                    const auto *below = terrain.cells.get( column.position + tripoint_rel_ms::below );
                    // Presentation cutaways must not open a path through physical floors.
                    column.open_above = body_cell && above && !body_cell->ceiling_present &&
                                        !body_cell->glass_ceiling && !body_cell->cutaway_ceiling &&
                                        above->open_air && !above->floor_present;
                    column.open_below = body_cell && below && !body_cell->floor_present &&
                                        !below->ceiling_present && !below->glass_ceiling &&
                                        !below->cutaway_ceiling;
                }
                float strongest = 0.f;
                for( const auto &emitter : scene.lights ) {
                    if( emitter.position == image.position && emitter.kind != fp3d_snapshot::light_kind::beam &&
                        emitter.intensity > strongest && std::isfinite( emitter.elevation ) ) {
                        strongest = emitter.intensity;
                        result.vrm_local_light_height = emitter.elevation;
                    }
                }
                fp3d_iris::virtual_material material;
                material.shader_id = "minecraft:player";
                material.native_id = "cdda:" + image.id;
                result.vrm_player_material = iris_entities->resolve( material ).value_or( -1 );
            }
        }
        if( image.is_avatar && !overhead && ( !external_avatar || avatar_opacity <= 0.f ) ) {
            return;
        }
        const auto *support = known_cell( image.position );
        const bool item = image.kind == sprite_kind::item;
        const bool priority_actor = overhead &&
                                    ( image.kind == sprite_kind::character || image.kind == sprite_kind::monster );
        const bool fade = overhead && support && support->open_structure_above &&
                          open_structure_opacity < 1.f;
        if( item && support && support->furniture &&
            fp3d_furniture::shows_contents( support->furniture->shape ) ) {
            if( support->known != fp3d_snapshot::knowledge::visible || support->exterior_only ||
                !storage_items.insert( image.position ).second ) {
                return;
            }
        }
        // The drawn height comes from the 3D actor-size setting. The quad is
        // anchored at the feet and centred on the tile, so shrinking keeps
        // ground contact and centre alignment; picking still uses the native
        // `image.height` so reach and hit rules never follow a display option.
        const float height = image.height * image.display_scale;
        const float half = height * .5f;
        // Resolve the same frame for the picture and the fitted billboard proportions.
        const unsigned animation_phase =
            image.is_avatar ? 0u : static_cast<unsigned>( std::hash<tripoint_abs_ms>{}( image.position ) );
        const auto loose = item ? fp3d_stone::item( image.id ) : fp3d_stone::loose_stone{};
        unsigned frame_roll = 0;
        auto uv = loose.art.source ? fp3d_materials::lookup_furniture_gpu( image.id, 0 ).side :
                  fp3d_materials::sprite_frame_uv( image, now, animation_phase, &frame_roll );
        auto quad = loose.art.source ?
                    fp3d_materials::sprite_quad{ -.5f * loose.width, .5f * loose.width, 0, loose.height } :
                    fp3d_materials::sprite_billboard( image, uv );
        const auto stride = walk.placement( height );
        const auto middle = stride.project( ( quad.left + quad.right ) * .5f, ( quad.bottom + quad.top ) * .5f );
        const auto center = fp3d_geometry::billboard_position( { visual_x, base, visual_y }, right, up,
                            middle.x, middle.y );
        const float radius = std::max( height * .74f, std::hypot( quad.right - quad.left,
                                       quad.top - quad.bottom ) * .5f );
        if( !sprite_view.contains( center[0] - pose.eye.x, center[1] - pose.eye.height,
                                   center[2] - pose.eye.y, radius ) ) {
            return;
        }
        const bool bedding = !overhead && item && support && support->furniture &&
                             ( support->furniture->shape == furniture_kind::bed ||
                               support->furniture->shape == furniture_kind::bed_frame );
        const bool struck = hit_only || ( image.kind == sprite_kind::monster &&
                            std::any_of( hits.begin(), hits.end(), [&]( const auto &hit ) {
            return !hit.last_visible && hit.actor.matches( image );
        } ) );
        const bool fade_avatar = image.is_avatar && !overhead && avatar_opacity < 1.f;
        const auto append_faded_sprite = [&]( Uint32 index, fp3d_gpu::mesh_instance instance ) {
            instance.tint[3] *= fade_avatar ? avatar_opacity : open_structure_opacity;
            const auto first = static_cast<Uint32>( result.instances.size() );
            result.instances.push_back( instance );
            sorted_blends.push_back( { blend_depth( instance, 0.f ), { index, sprite_count( index ), first, 1 } } );
            sorted_blends.back().draw.material_class = fp3d_iris::material_class::translucent;
        };
        const bool player_struck = image.kind == sprite_kind::character &&
                                   fp3d_player_hit::active( image.creature_entity_id, hit_time );
        if( !underlay && ( struck || player_struck ) && hit_icon ) {
            // Use the body's plane, including the tilted overhead billboard. A small
            // offset along its normal keeps the hit clear of the body's depth.
            const float rise = ( height - fp3d_geometry::billboard_lift ) * .5f;
            const float extent = height * .36f;
            // Clear the depth of the mesh torso as well as flat sprite layers.
            const float bias = vrm_avatar ? .45f : .012f;
            fp3d_gpu::mesh_instance impact;
            impact.offset = { visual_x - bias * right[2] * up[1],
                              base + bias * ( right[2] * up[0] - right[0] * up[2] ),
                              visual_y + bias * right[0] * up[1], fp3d_gpu::unlit_cutout( .25f ) };
            impact.uv_rect = { hit_icon->left, hit_icon->top, hit_icon->right, hit_icon->bottom };
            const auto index = sprite_mesh( false, { -extent, extent, rise - extent, rise + extent },
                                            sprite_plane::actor );
            if( fade ) {
                impact.offset[3] = -2.f;
                append_faded_sprite( index, impact );
            } else {
                badges.emplace_back( index, impact );
                if( priority_actor ) {
                    add_priority_actor( result.priority_actor_badges, index, impact );
                }
            }
        }
        if( hit_only ) {
            return;
        }
        const float flash = struck && !hit_icon ? fp3d_compositor::hit_flash( image.position ) : 0.f;
        // Status cues and targeting are not implied by the billboard's bounds.
        // Leave highlighted items, player/NPCs, indicators, and shadows alone.
        bool photon_roof_hidden = false;
        if( ( early_native_entities || ( photon_overhead_items && item && !fade ) ) &&
            blockers && !highlighted && !bedding && !image.is_avatar &&
            !image.alerted && !image.revivable && !image.bleeding && !image.multiple_items &&
            image.status_icons.empty() && !struck &&
            ( item || ( !overhead && image.kind == sprite_kind::monster ) ) ) {
            const std::array<float, 3> position{ visual_x, base, visual_y };
            const auto first = fp3d_geometry::billboard_position( position, right, up, quad.left, quad.bottom );
            fp3d_vehicle::gpu_body_bounds bounds{ first, first };
            for( float x : { quad.left, quad.right } ) {
                for( float y : { quad.bottom, quad.top } ) {
                    const auto point = fp3d_geometry::billboard_position( position, right, up, x, y );
                    for( size_t axis = 0; axis < point.size(); ++axis ) {
                        bounds.min[axis] = std::min( bounds.min[axis], point[axis] );
                        bounds.max[axis] = std::max( bounds.max[axis], point[axis] );
                    }
                }
            }
            if( loose.art.source ) {
                // Include the full footprint, also for small groups of loose gravel.
                const float extent = std::max( .12f, .5f * std::max( loose.width, loose.depth ) );
                bounds.min = { visual_x - extent, base, visual_y - extent };
                bounds.max = { visual_x + extent, base + loose.height, visual_y + extent };
            }
            for( size_t axis = 0; axis < first.size(); ++axis ) {
                bounds.min[axis] -= .025f;
                bounds.max[axis] += .025f;
            }
            if( early_native_entities && bounds_can_skip( bounds, false ) ) {
                ++result.camera_occluded_sprites;
                return;
            }
            // Require the jitter-safe interior of the mask for Photon.
            photon_roof_hidden = photon_overhead_items && coverage->hides( bounds.min, bounds.max, true );
        }
        const bool creature_sprite = image.kind == sprite_kind::character ||
                                     image.kind == sprite_kind::monster;
        if( !vrm_avatar && iris_opaque && !photon_roof_hidden && ( image.is_avatar || creature_sprite ) ) {
            const float w = quad.right - quad.left;
            const float h = quad.top - quad.bottom;
            const float half_width = ( w * stride.cosine + h * std::abs( stride.sine ) ) * .5f;
            const float half_height = ( h * stride.cosine + w * std::abs( stride.sine ) ) * .5f;
            std::array<float, 3> extent{};
            for( size_t i = 0; i < extent.size(); ++i ) {
                extent[i] = std::abs( right[i] ) * half_width + std::abs( up[i] ) * half_height;
            }
            auto bounds = fp3d_gpu_camera_math::screen_bounds(
                              result.camera, center, extent, { 4.f / width, 4.f / height } );
            if( image.is_avatar ) {
                result.iris_avatar_sprite_bounds = bounds;
            } else {
                for( float &edge : bounds ) {
                    edge = std::clamp( edge, 0.f, 1.f );
                }
                const auto area = []( const iris_actor_rect &rect ) {
                    return std::max( 0.f, rect[2] - rect[0] ) * std::max( 0.f, rect[3] - rect[1] );
                };
                if( area( bounds ) > 0.f ) {
                    if( result.iris_actor_count < iris_actor_history_limit ) {
                        result.iris_actor_bounds[result.iris_actor_count++] = bounds;
                    } else {
                        auto smallest = std::min_element( result.iris_actor_bounds.begin(),
                        result.iris_actor_bounds.end(), [&]( const auto &a, const auto &b ) {
                            return area( a ) < area( b );
                        } );
                        if( area( bounds ) > area( *smallest ) ) {
                            *smallest = bounds;
                        }
                    }
                }
            }
        }
        int step = -1;
        int variant = creature_walk && uv && !bedding && !quad.symbol ?
                            fp3d_materials::zombie_walk_variant( image ) : 0;
        if( variant ) {
            // Native entity IDs are only present in realtime. Keep the roll
            // in a separate key space for turn-based snapshots.
            const uint64_t actor = image.creature_entity_id ? image.creature_entity_id :
                                   ( uint64_t{ 1 } << 63 ) | *image.monster_sprite_roll;
            step = creature_walk->update( actor, image.position.x() + double( motion[0] ),
                                          image.position.y() + double( motion[1] ), image.position.z(), walk_time,
                                          image.zombie_playback_rate );
        }
        const int down = realtime::life::falling( image.fall_frame ) ? image.fall_frame :
                         realtime::life::select( image.fall_frame, animate_revival, animate_falls );
        if( growth ) {
            step = realtime::evolution::first;
            variant = 0;
        } else if( down >= 0 && image.kind == sprite_kind::monster &&
            uv && !bedding && image.id != "unknown_monster" ) {
            variant = quad.symbol ? -1 : fp3d_materials::monster_fall_profile( image, frame_roll );
            step = down;
        } else if( animate_attacks && image.attack_frame >= 0 && uv && !bedding &&
                   image.kind == sprite_kind::monster && image.id != "unknown_monster" &&
                   fp3d_materials::supports_attack_cues() ) {
            const int art = quad.symbol ? fp3d_creature_attack::glyph :
                            fp3d_materials::attack_variant( image, frame_roll, *uv );
            if( art ) {
                variant = art;
                step = image.attack_frame;
            }
        }
        Uint32 mesh = 0;
        if( loose.art.source ) {
            const auto [it, inserted] = stone_meshes.try_emplace( image.id,
                                        static_cast<Uint32>( result.geometry.indices.size() ) );
            mesh = it->second;
            if( inserted ) {
                fp3d_stone::loose_mesh( result.geometry, image.id, loose );
                animated_counts[mesh] = static_cast<Uint32>( result.geometry.indices.size() - mesh );
            }
        } else if( !vrm_avatar ) {
            mesh = sprite_mesh( bedding, quad, creature_sprite ? sprite_plane::actor : sprite_plane::world,
                                stride, step >= 0 ? variant : 0, step,
                                step >= 0 && image.mirrored && !quad.symbol, growth );
        }
        fp3d_gpu::mesh_instance sprite;
        sprite.offset = { visual_x, base, visual_y, 1.f };
        sprite.tint = { .8f, .25f, .7f, 1.f };
        if( loose.art.source ) {
            sprite.tint = { .57f, .55f, .51f, 1.f };
        }
        if( uv ) {
            if( image.mirrored && !quad.symbol ) {
                std::swap( uv->left, uv->right );
            }
            sprite.uv_rect = { uv->left, uv->top, uv->right, uv->bottom };
            sprite.offset[3] = flash > 0.f ? fp3d_gpu::unlit_cutout( .5f ) : 0.f;
            const float flash_tint = .9f - .72f * flash;
            sprite.tint = { flash > 0.f ? 1.f : .9f, flash_tint, flash_tint, 1.f };
        }
        if( highlighted ) {
            sprite.offset[3] = uv && !loose.art.source ? fp3d_gpu::white_sprite_material :
                               fp3d_gpu::white_model_material;
        }
        // The model has its own depth pass. Its regular status badges are still drawn below.
        if( !vrm_avatar && ( fade_avatar || ( fade && !image.is_avatar ) ) ) {
            sprite.offset[3] = uv ? fp3d_gpu::faded_texture_material : fp3d_gpu::faded_solid_material;
            append_faded_sprite( mesh, sprite );
            if( image.is_avatar ) {
                sorted_blends.back().draw.shadow_caster = iris_caster::entity;
                sorted_blends.back().draw.iris_player_shadow = true;
            }
        } else if( !vrm_avatar ) {
            std::optional<int> model_id;
            std::optional<int> terrain_material;
            int item_id = -1;
            const bool can_light = iris_opaque && !highlighted && flash <= 0.f && ( uv || solid_texel );
            if( can_light && !uv ) {
                set_solid_texel( sprite );
            }
            if( iris_entities && can_light ) {
                fp3d_iris::virtual_material material;
                if( image.kind == sprite_kind::item ) {
                    material.shader_id = "minecraft:item";
                    model_id = iris_entities->resolve( material ).value_or( -1 );
                    material.shader_id.clear();
                    material.native_id = "cdda:" + image.id;
                    if( iris_items ) {
                        item_id = iris_items->resolve( material ).value_or( -1 );
                    }
                } else {
                    material.native_id = "cdda:" + image.id;
                    if( image.is_avatar ) {
                        material.shader_id = "minecraft:player";
                    }
                    model_id = iris_entities->resolve( material ).value_or( -1 );
                }
            } else if( iris_materials && can_light ) {
                terrain_material = -1;
            }
            // Keep physical depth and shadow participation in the normal world.
            // The presentation pass restores pixels hidden by walls/furniture.
            // Only the unmodified, unclassified item material has a verified
            // static vertex position. Keep the exact caster for shadow/LPV.
            const bool casts_only = photon_roof_hidden && model_id && *model_id == 10100 && item_id == -1;
            result.camera_shadow_only_sprites += casts_only;
            append_sprite( mesh, sprite, first_sprite_batch, iris_caster::entity,
                           model_id, item_id, terrain_material,
                           highlighted ? fp3d_iris::material_class::presentation :
                           flash > 0.f ? fp3d_iris::material_class::emissive :
                           uv ? fp3d_iris::material_class::cutout : fp3d_iris::material_class::opaque,
                           image.is_avatar, casts_only );
            if( priority_actor ) {
                add_priority_actor( result.priority_actors, mesh, sprite );
                // A display-space visibility floor, separate from the real lit
                // entity and shadow caster. Keep the pack lighting underneath.
                auto readable = sprite;
                readable.tint[3] = .55f;
                // The native cutout checks alpha after tint multiplication.
                readable.offset[3] = uv || can_light ?
                                     fp3d_gpu::unlit_cutout( .5f * readable.tint[3] ) : 2.f;
                add_priority_actor( result.readable_actors, mesh, readable );
            }
        }
        if( underlay ) {
            return;
        }
        if( !growth && ( step >= realtime::monster_attack::special_first ||
              ( variant == fp3d_creature_attack::glyph && step >= realtime::monster_attack::first ) ) &&
            !vrm_avatar && !fade && !highlighted ) {
            // One unlit, depth-tested batch per casting monster. Do not
            // project sparks into the atlas, the shadow map or the hit mask.
            const Uint32 start = result.geometry.indices.size();
            fp3d_geometry::quad_mesh_sink glow( result.geometry );
            const auto point = [&]( float x, float y ) {
                const auto pos = fp3d_geometry::billboard_position( {}, right, up,
                                 quad.left + x * ( quad.right - quad.left ),
                                 quad.top - y * ( quad.top - quad.bottom ) );
                glow.point( pos[0], pos[1], pos[2] );
            };
            fp3d_creature_attack::cast_fx( variant, step, image.mirrored,
            [&]( const fp3d_creature_attack::accent &p ) {
                glow.color( ( p.rgb >> 16 ) / 255.f, ( p.rgb >> 8 & 255 ) / 255.f, ( p.rgb & 255 ) / 255.f );
                point( p.l, p.b );
                point( p.r, p.b );
                point( p.r, p.t );
                point( p.l, p.t );
            } );
            if( result.geometry.indices.size() > start ) {
                animated_counts[start] = result.geometry.indices.size() - start;
                fp3d_gpu::mesh_instance fx;
                fx.offset = { visual_x - .006f * right[2] * up[1],
                              base + .006f * ( right[2] * up[0] - right[0] * up[2] ),
                              visual_y + .006f * right[0] * up[1], 2.f };
                fx.tint = { 1.f, 1.f, 1.f, 1.f };
                append_sprite( start, fx, first_sprite_batch, iris_caster::unclassified,
                               {}, -1, {}, fp3d_iris::material_class::emissive );
                if( priority_actor ) {
                    add_priority_actor( result.priority_actors, start, fx );
                }
            }
        }
        result.sprite_count += !vrm_avatar;
        if( bedding ) {
            return; // The legacy flat bedding path returns before drawing badges.
        }

        unsigned displayed = 0;
        const auto add_badge = [&]( const std::string &id, bool actor_status = false ) {
            if( displayed >= 4 ) {
                return;
            }
            auto icon = actor_status && image.kind == sprite_kind::character ?
                        fp3d_materials::lookup_gpu(
                            std::string( image.male ? "$status:overlay_male_" : "$status:overlay_female_" ) +
                            id.substr( 8 ) ) : std::nullopt;
            if( !icon ) {
                icon = fp3d_materials::lookup_gpu( "$status:" + id );
            }
            if( !icon ) {
                return;
            }
            const float size = item ? .30f : std::min( .30f, height * .22f );
            const float side = half + size * .6f;
            const float top = height - fp3d_geometry::billboard_lift;
            // Start at the body's top edge, then step down along screen up.
            // A pitched first-person camera still sees a straight column.
            const float drop = size * ( 1.f + displayed * 1.08f );
            fp3d_gpu::mesh_instance badge;
            badge.offset = { visual_x + right[0] * side + up[0] * top - camera_up[0] * drop,
                             base + up[1] * top - camera_up[1] * drop,
                             visual_y + right[2] * side + up[2] * top - camera_up[2] * drop,
                             fp3d_gpu::unlit_cutout( .5f ) };
            badge.uv_rect = { icon->left, icon->top, icon->right, icon->bottom };
            const auto index = sprite_mesh( false, { -size * .5f, size * .5f, 0.f, size }, sprite_plane::badge );
            if( fade ) {
                badge.offset[3] = -2.f;
                append_faded_sprite( index, badge );
            } else {
                badges.emplace_back( index, badge );
                if( priority_actor ) {
                    add_priority_actor( result.priority_actor_badges, index, badge );
                }
            }
            ++displayed;
        };
        if( loose.art.source && image.multiple_items ) { add_badge( "highlight_item" ); }
        if( image.revivable ) { add_badge( "zombie_revival_indicator" ); }
        if( show_creature_overlay_icons ) {
            if( image.alerted ) { add_badge( "overlay_hostile_sees_player" ); }
            if( image.bleeding ) { add_badge( "overlay_effect_bleed", true ); }
            for( const auto &id : image.status_icons ) {
                add_badge( id, true );
            }
        }
    };
    for( const auto &image : scene.sprites ) {
        if( const auto *support = terrain.cells.get( image.position );
            overhead && support && fp3d_snapshot::hidden_by_cutaway( scene, *support ) ) { continue; }
        if( animate_deaths && image.kind == fp3d_snapshot::sprite_kind::item &&
            std::any_of( scene.collapses.begin(), scene.collapses.end(), [&]( const auto &body ) {
                return body.covers( image.position, image.id, hit_time );
            } ) ) {
            continue;
        }
        if( animate_revival && realtime::life::opening( image.fall_frame ) &&
            image.kind == fp3d_snapshot::sprite_kind::monster ) {
            fp3d_snapshot::sprite corpse;
            corpse.position = image.position;
            corpse.kind = fp3d_snapshot::sprite_kind::item;
            corpse.id = "corpse_" + image.id;
            corpse.height = .3f;
            corpse.elevation = image.elevation;
            draw_world_sprite( corpse, false );
            continue;
        }
        if( pickup_item && image.kind == fp3d_snapshot::sprite_kind::item &&
            image.position == pickup_item->position ) {
            pickup_item->height = image.height;
            pickup_item->display_scale = image.display_scale;
            pickup_item->elevation = image.elevation;
            continue;
        }
        const int growth = image.evolution.frame( hit_time );
        if( growth >= 0 && realtime::life::select( image.fall_frame, animate_revival, animate_falls ) < 0 &&
            image.kind == fp3d_snapshot::sprite_kind::monster &&
            fp3d_materials::native_evolution_pair( image.evolution.from, image.id ) ) {
            namespace evo = fp3d_evolution;
            auto old = image;
            old.id = image.evolution.from;
            // Peer snapshots use the default billboard height except for
            // explicitly fitted art. Match the previous camera's actual quad.
            if( peer_camera ) {
                const float fitted = fp3d_snapshot::fitted_monster_height( old.id );
                old.height = fitted > 0 ? fitted : 1.8f;
            } else {
                old.height = evo::original_height( old.id );
            }
            const auto skin = [&]( fp3d_snapshot::sprite body ) -> std::optional<evo::skin> {
                unsigned roll = 0;
                const auto uv = fp3d_materials::sprite_frame_uv( body, now,
                                static_cast<unsigned>( std::hash<tripoint_abs_ms>{}( body.position ) ), &roll );
                body.mirrored = false;
                body.attack_frame = growth;
                const auto q = fp3d_materials::sprite_billboard( body, uv );
                if( !uv || q.symbol ) {
                    return std::nullopt;
                }
                const int key = fp3d_materials::attack_variant( body, roll, *uv );
                if( key >= 0 ) {
                    return std::nullopt;
                }
                const auto &s = fp3d_creature_attack::thread_images().cells.at( key );
                return evo::skin{ s, { q.left, -q.top, q.right - q.left, q.top - q.bottom } };
            };
            const auto a = skin( old ), b = skin( image );
            if( a && b && &a->s != &b->s ) {
                const auto pose = evo::draw( *a, *b, growth );
                const bool show_new = !pose.parts[1].strips.empty();
                if( !pose.parts[0].strips.empty() ) {
                    draw_world_sprite( old, false, false, &pose.parts[0], show_new );
                }
                if( show_new ) {
                    draw_world_sprite( image, false, false, &pose.parts[1] );
                }
                continue;
            }
        }
        draw_world_sprite( image, false );
    }
    // Render separately so the collapsed picture can never be targeted or clicked.
    if( animate_deaths ) {
        for( const auto &body : scene.collapses ) {
            const auto *cell = terrain.cells.get( body.position );
            const int frame = body.frame( hit_time );
            if( frame < 0 || !cell || cell->known != fp3d_snapshot::knowledge::visible ||
                ( overhead && fp3d_snapshot::hidden_by_cutaway( scene, *cell ) ) ) {
                continue;
            }
            fp3d_snapshot::sprite image;
            image.position = body.position;
            image.id = body.type;
            image.mirrored = body.left;
            image.fall_frame = frame;
            image.monster_sprite_roll = tile_variation::mix_seed( tile_variation::entity_seed( body.entity ) );
            const float weight = std::max( 0.f, 1.f - ( frame - realtime::life::collapse ) / 12.f );
            image.realtime_offset = std::array<float, 2>{ body.offset_x * weight, body.offset_y * weight };
            image.elevation = fp3d_pit::surface_height( cell->terrain );
            const float height = fp3d_snapshot::fitted_monster_height( body.type );
            if( height > 0.f ) {
                image.height = height;
            }
            draw_world_sprite( image, false );
        }
    }
    for( const auto &hit : hits ) {
        if( !hit.last_visible || !hit_icon ) {
            continue;
        }
        const auto *cell = terrain.cells.get( hit.last_visible->position );
        if( cell && cell->known == fp3d_snapshot::knowledge::visible &&
            !( overhead && fp3d_snapshot::hidden_by_cutaway( scene, *cell ) ) ) {
            draw_world_sprite( *hit.last_visible, false, true );
        }
    }
    if( pickup_item ) {
        draw_world_sprite( *pickup_item, true );
    }
    // Preserve decal order and their small elevation offsets. Each cutout
    // draw writes only the covered texels; empty texels expose the floor below.
    if( !iris_ground_layers.empty() ) {
        using namespace fp3d_geometry;
        const Uint32 index = static_cast<Uint32>( result.geometry.indices.size() );
        std::vector<draw_range> ranges;
        primitive_mesh_sink sink( result.geometry, ranges );
        sink.begin( primitive::quads );
        floor_face( sink, 0, 0, 0, *unit_uv, .5f );
        sink.end();
        for( const auto &layer : iris_ground_layers ) {
            const auto first = static_cast<Uint32>( result.instances.size() );
            result.instances.push_back( layer.instance );
            if( !result.batches.empty() ) {
                auto &previous = result.batches.back();
                if( previous.iris_ground_decal && previous.iris_terrain_material == layer.material &&
                    previous.iris_overhead_occluded == layer.overhead_occluded &&
                    previous.first_instance + previous.instance_count == first ) {
                    ++previous.instance_count;
                    continue;
                }
            }
            batch draw{ index, 6, first, 1 };
            draw.iris_terrain_material = layer.material;
            draw.iris_terrain_solid = false;
            draw.iris_ground_decal = true;
            draw.iris_overhead_occluded = layer.overhead_occluded;
            result.batches.push_back( draw );
        }
    }
    if( held_player && result.vrm_player_position && result.vrm_player_visible &&
        result.vrm_player_opacity >= .99f ) {
        const Uint32 first = static_cast<Uint32>( result.geometry.indices.size() );
        held_player->append_held_mesh( result.geometry );
        const Uint32 count = static_cast<Uint32>( result.geometry.indices.size() ) - first;
        if( count ) {
            const auto &pos = *result.vrm_player_position;
            fp3d_gpu::mesh_instance instance;
            instance.offset = { pos[0], pos[1], pos[2], 1.f };
            result.batches.push_back( { first, count, static_cast<Uint32>( result.instances.size() ), 1 } );
            // A white atlas sample preserves the baked colours in the
            // entity program. Native solid draws still use their own mode.
            set_solid_texel( instance );
            bind_held_prop_material( result.batches.back(), scene.held_item_type,
                                     solid_texel ? iris_entities : nullptr, iris_items, iris_basic );
            result.instances.push_back( instance );
        }
    }
    result.opaque_batches = static_cast<Uint32>( result.batches.size() );
    if( include_landscape && !scene.unknown.empty() ) {
        using namespace fp3d_geometry;
        std::vector<draw_range> ranges;
        primitive_mesh_sink unknown( result.geometry, ranges );
        const Uint32 first = result.geometry.indices.size();
        unknown.begin( primitive::quads );
        for( const auto &span : scene.unknown ) {
            const auto offset = span.position - scene.origin;
            const float x = offset.x() + ( span.width - 1 ) * .5f;
            const float top = offset.z() * fp3d_camera::floor_height;
            const float bottom = top - fp3d_camera::floor_height;
            const float z = offset.y();
            const float radius = std::hypot( span.width * .5f, fp3d_camera::floor_height * .5f, .5f );
            if( !world_view.contains( x - pose.eye.x, ( top + bottom ) * .5f - pose.eye.height,
                                     z - pose.eye.y, radius ) ) {
                continue;
            }
            box_faces( unknown, x, z, span.width, 1, bottom, top, unit_uv, false,
                       static_cast<const fp3d_materials::furniture_uv *>( nullptr ), true );
            unknown.point( x - span.width * .5f, bottom, z - .5f );
            unknown.point( x + span.width * .5f, bottom, z - .5f );
            unknown.point( x + span.width * .5f, bottom, z + .5f );
            unknown.point( x - span.width * .5f, bottom, z + .5f );
        }
        unknown.end();
        const Uint32 count = static_cast<Uint32>( result.geometry.indices.size() ) - first;
        if( count ) {
            fp3d_gpu::mesh_instance material;
            const float shade = .035f + .20f * daylight;
            material.offset[3] = fp3d_gpu::unknown_background_material;
            material.tint = { shade, shade, shade, 1.f };
            result.unknown_background = batch{ first, count, static_cast<Uint32>( result.instances.size() ), 1 };
            result.instances.push_back( material );
        }
    }
    for( const auto &[index, instance] : badges ) {
        append_sprite( index, instance, result.opaque_batches, iris_caster::unclassified,
                       {}, -1, {}, fp3d_iris::material_class::presentation );
    }
    result.badge_end = static_cast<Uint32>( result.batches.size() );
    result.badge_count = badges.size();
    result.pane_count = panes.size();
    result.ground_layer_count = ground_layers.size() + iris_ground_layers.size();
    if( !ground_layers.empty() ) {
        const auto first_index = static_cast<Uint32>( result.geometry.indices.size() );
        using namespace fp3d_geometry;
        std::vector<draw_range> ranges;
        primitive_mesh_sink decal_sink( result.geometry, ranges );
        decal_sink.begin( primitive::quads );
        floor_face( decal_sink, 0, 0, 0, *unit_uv, .5f );
        decal_sink.end();
        result.batches.push_back( { first_index, 6, static_cast<Uint32>( result.instances.size() ),
                                    static_cast<Uint32>( ground_layers.size() ) } );
        result.batches.back().material_class = fp3d_iris::material_class::translucent;
        result.instances.insert( result.instances.end(), ground_layers.begin(), ground_layers.end() );
    }
    struct field_animation {
        std::vector<fp3d_materials::field_frame> frames;
        unsigned ticks = 0;
    };
    struct field_draw {
        float distance_squared;
        float height;
        fp3d_gpu::mesh_instance instance;
        fp3d_iris::material_class material;
    };
    std::unordered_map<std::string, field_animation> field_animations;
    std::vector<field_draw> fields;
    for( const auto &image : scene.sprites ) {
        if( const auto *support = terrain.cells.get( image.position );
            overhead && support && fp3d_snapshot::hidden_by_cutaway( scene, *support ) ) { continue; }
        if( image.kind != fp3d_snapshot::sprite_kind::field || image.height <= 0.f ) {
            continue;
        }
        const auto rel = image.position - scene.origin;
        const auto *support = known_cell( image.position );
        const float ramp_height = support && support->is_ramp ?
                                  fp3d_ramp::plane( *support, known_cell ).center : 0.f;
        const float base = rel.z() * fp3d_camera::floor_height + image.elevation + ramp_height;
        const float half = image.height * .5f;
        if( !sprite_view.contains( rel.x() + up[0] * half - pose.eye.x,
                                   base + up[1] * half - pose.eye.height,
                                   rel.y() + up[2] * half - pose.eye.y, image.height * .74f ) ) {
            continue;
        }
        auto [entry, inserted] = field_animations.try_emplace( fp3d_materials::sprite_key( image ) );
        auto &animation = entry->second;
        if( inserted ) {
            animation.frames = fp3d_materials::field_animation_gpu( image );
            for( const auto &frame : animation.frames ) {
                animation.ticks += static_cast<unsigned>( std::max( 0, frame.ticks ) );
            }
        }
        if( !animation.ticks ) {
            continue;
        }
        const auto phase = std::hash<tripoint_abs_ms>{}( image.position );
        auto tick = ( now / 17 + phase ) % animation.ticks;
        std::optional<fp3d_materials::uv_rect> uv;
        for( const auto &frame : animation.frames ) {
            const auto duration = static_cast<unsigned>( std::max( 0, frame.ticks ) );
            if( tick < duration ) {
                uv = frame.uv;
                break;
            }
            tick -= duration;
        }
        if( !uv ) {
            // Atlas pressure may evict an individual animation frame. Keep
            // the first available native frame instead of blinking the field.
            const auto fallback = std::find_if( animation.frames.begin(), animation.frames.end(),
            []( const auto &frame ) { return frame.uv.has_value(); } );
            if( fallback == animation.frames.end() ) {
                continue;
            }
            uv = fallback->uv;
        }
        if( image.mirrored ) {
            std::swap( uv->left, uv->right );
        }
        fp3d_gpu::mesh_instance instance;
        // Non-emitting clouds retain alpha but receive native lights and shadows
        // before pack compositing. Emitting fields retain their luminous art.
        instance.offset = { static_cast<float>( rel.x() ), base, static_cast<float>( rel.y() ),
                            iris_opaque && !image.field_emissive ?
                            fp3d_gpu::lit_texture_without_cutout : -2.f };
        instance.uv_rect = { uv->left, uv->top, uv->right, uv->bottom };
        // Elevated field billboards are diffuse clouds; ground-anchored energy art retains its alpha.
        instance.tint[3] = image.elevation > 0.f ?
                           std::clamp( .40f + .15f * image.field_intensity, .4f, .85f ) : 1.f;
        if( overhead && support && support->open_structure_above && open_structure_opacity < 1.f ) {
            instance.tint[3] *= open_structure_opacity;
            fading_open_panes = true;
        }
        const float dx = rel.x() - pose.eye.x;
        const float dy = base + half - pose.eye.height;
        const float dz = rel.y() - pose.eye.y;
        fields.push_back( { dx * dx + dy * dy + dz * dz, image.height, instance,
                            image.field_emissive ? fp3d_iris::material_class::emissive :
                            fp3d_iris::material_class::particle } );
    }
    std::stable_sort( fields.begin(), fields.end(), []( const field_draw &a, const field_draw &b ) {
        return a.distance_squared > b.distance_squared;
    } );
    const bool merge_avatar_blends = result.vrm_player_visible &&
                                    ( sort_avatar_transparency || result.vrm_player_opacity < 1.f );
    const bool sort_blends = merge_avatar_blends || fading_open_panes || !sorted_blends.empty() ||
                             !fading_vehicles.empty() || glass_texel || clear_glass;
    const size_t first_field_batch = result.batches.size();
    for( const auto &field : fields ) {
        const auto index = sprite_mesh( false, { -field.height * .5f, field.height * .5f, 0.f,
                                               field.height - fp3d_geometry::billboard_lift } );
        if( sort_blends ) {
            const auto instance = static_cast<Uint32>( result.instances.size() );
            result.instances.push_back( field.instance );
            sorted_blends.push_back( { blend_depth( field.instance, field.height * .5f ),
                                       { index, 6, instance, 1 } } );
            sorted_blends.back().draw.material_class = field.material;
        } else {
            append_sprite( index, field.instance, first_field_batch, iris_caster::unclassified,
                           {}, -1, {}, field.material );
        }
    }
    result.animated_field_count = fields.size();
    if( sort_blends ) {
        for( const auto &draw : translucent_models ) {
            for( Uint32 n = 0; n < draw.instance_count; ++n ) {
                const auto instance = draw.first_instance + n;
                const float depth = blend_depth( result.instances[instance], fp3d_camera::floor_height * .5f );
                auto part = draw;
                part.first_instance = instance;
                part.instance_count = 1;
                sorted_blends.push_back( { depth, part } );
            }
        }
    } else {
        result.batches.insert( result.batches.end(), translucent_models.begin(), translucent_models.end() );
    }

    if( include_landscape && !scene.weather.columns.empty() &&
        scene.weather.particles != fp3d_weather::precipitation::none ) {
        const bool rain = scene.weather.particles == fp3d_weather::precipitation::rain;
        const bool anomaly = scene.weather.particles == fp3d_weather::precipitation::anomaly;
        const float light = .3f + .65f * daylight;
        const Uint32 first = static_cast<Uint32>( result.geometry.indices.size() );
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_geometry::primitive_mesh_sink weather_sink( result.geometry, ranges );
        weather_sink.begin( fp3d_geometry::primitive::quads );
        fp3d_weather::visit_particles( scene.weather, scene.origin, now,
        [&]( const fp3d_weather::particle &p ) {
            if( !sprite_view.contains( p.x - pose.eye.x, p.y - pose.eye.height,
                                       p.z - pose.eye.y, .6f ) ) {
                return;
            }
            const float depth = result.camera.transform( p.x, p.y, p.z )[3];
            const float size = rain ? std::max( .001f, depth / ( width * std::hypot(
                                                    camera->elements[0], camera->elements[2] ) ) ) :
                               anomaly ? .04f : .025f;
            const float dx = right[0] * size;
            const float dz = right[2] * size;
            const float end_x = rain ? p.end_x : p.x;
            const float end_y = rain ? p.end_y : p.y - size;
            const float end_z = rain ? p.end_z : p.z;
            const float top = p.y + ( rain ? 0.f : size );
            weather_sink.point( p.x - dx, top, p.z - dz );
            weather_sink.point( end_x - dx, end_y, end_z - dz );
            weather_sink.point( end_x + dx, end_y, end_z + dz );
            weather_sink.point( p.x + dx, top, p.z + dz );
        } );
        weather_sink.end();
        const Uint32 indices = static_cast<Uint32>( result.geometry.indices.size() ) - first;
        if( indices ) {
            fp3d_gpu::mesh_instance material;
            material.offset[3] = 2.f;
            material.tint = rain ? std::array<float, 4>{ light * .68f, light * .83f, light, .48f } :
                            anomaly ? std::array<float, 4>{ .65f, .24f, .93f, .65f } :
                            std::array<float, 4>{ light, light, light, .8f };
            const float weather_u = rain ? .25f : .75f;
            material.uv_rect = { weather_u, .5f, weather_u, .5f };
            result.batches.push_back( { first, indices, static_cast<Uint32>( result.instances.size() ), 1 } );
            result.batches.back().iris_weather = !anomaly;
            result.batches.back().material_class = anomaly ? fp3d_iris::material_class::particle :
                                                   fp3d_iris::material_class::weather;
            result.instances.push_back( material );
        }
    }

    std::vector<fp3d_geometry::draw_range> vehicle_glass_ranges;
    const std::array<float, 4> clear_vehicle_glass{ 1.f, 1.f, 1.f, clear_glass_opacity };
    std::vector<fp3d_vehicle::gpu_vehicle_draw_group> vehicle_glass_groups;
    result.vehicle_pane_count = fp3d_vehicle::append_gpu_vehicle_glass( scene, sprite_view, pose.eye,
                                result.geometry, vehicle_glass_ranges, clear_glass ? &clear_vehicle_glass : nullptr,
                                fading_vehicles.empty() ? nullptr : &vehicle_glass_groups, static_cast<std::uint64_t>( now ), rider_visual );
    const auto vehicle_glass_id = vehicle_glass_ranges.empty() ? std::nullopt : glass_id( "vehicle_glass" );
    std::map<std::pair<bool, bool>, Uint32> glass_materials;
    size_t glass_group = 0;
    for( size_t index = 0; index < vehicle_glass_ranges.size(); ++index ) {
        const auto &range = vehicle_glass_ranges[index];
        while( glass_group + 1 < vehicle_glass_groups.size() &&
               vehicle_glass_groups[glass_group + 1].first_range <= index ) {
            ++glass_group;
        }
        const bool fade = !vehicle_glass_groups.empty() &&
                          fading_vehicles.count( vehicle_glass_groups[glass_group].origin );
        const auto [instance, inserted] = glass_materials.emplace( std::make_pair( range.textured, fade ),
                                          result.instances.size() );
        if( inserted ) {
            fp3d_gpu::mesh_instance material;
            material.offset[3] = range.textured ? -2.f : 2.f;
            material.tint[3] = fade ? open_structure_opacity : 1.f;
            if( vehicle_glass_id ) {
                set_glass_texel( material );
                material.offset[3] = 2.f;
            }
            result.instances.push_back( material );
        }
        if( sort_blends ) {
            // Vehicle glazing is emitted as six indices per quad in world
            // coordinates, independent of the shared material instance.
            for( Uint32 i = range.first_index; i < range.first_index + range.index_count; i += 6 ) {
                const auto &a = result.geometry.vertices[result.geometry.indices[i]].position;
                const auto &b = result.geometry.vertices[result.geometry.indices[i + 2]].position;
                const float depth = result.camera.transform( ( a[0] + b[0] ) * .5f,
                                    ( a[1] + b[1] ) * .5f, ( a[2] + b[2] ) * .5f )[3];
                sorted_blends.push_back( { depth, { i, 6, instance->second, 1 } } );
                sorted_blends.back().draw.shadow_caster = iris_caster::entity;
                sorted_blends.back().draw.iris_glass_material = vehicle_glass_id;
                sorted_blends.back().draw.material_class = fp3d_iris::material_class::glass;
                sorted_blends.back().draw.clear_glass = clear_glass;
            }
        } else {
            result.batches.push_back( { range.first_index, range.index_count, instance->second, 1 } );
            result.batches.back().shadow_caster = iris_caster::entity;
        }
    }

    constexpr size_t min_cached_panes = 32;
    constexpr size_t max_cached_panes = 64 * 1024;
    const bool cache_panes = cache && cache->cache_pane_sorting && !blueprint && !peek_window &&
                             !fading_open_panes && panes.size() >= min_cached_panes &&
                             panes.size() <= max_cached_panes &&
                             std::all_of( panes.begin(), panes.end(), []( const auto &pane ) {
        return std::isfinite( pane.distance_squared );
    } );
    const auto distance_key = []( const sorted_pane &pane ) {
        return std::make_pair( pane.type == pane_shape::skylight, -pane.distance_squared );
    };
    const std::vector<size_t> *pane_order = nullptr;
    if( cache_panes ) {
        result.pane_distance_order_reused = cache->pane_distances.update( panes.size(), [&]( size_t i ) {
            return distance_key( panes[i] );
        } );
        pane_order = &cache->pane_distances.ordinals();
    } else {
        std::stable_sort( panes.begin(), panes.end(), []( const sorted_pane &a, const sorted_pane &b ) {
            const bool a_skylight = a.type == pane_shape::skylight;
            const bool b_skylight = b.type == pane_shape::skylight;
            return a_skylight != b_skylight ? !a_skylight : a.distance_squared > b.distance_squared;
        } );
    }
    const size_t pane_blend_begin = sorted_blends.size();
    constexpr size_t pane_shapes = static_cast<size_t>( pane_shape::skylight ) + 1;
    std::array<std::optional<Uint32>, pane_shapes> pane_indices{};
    if( sort_blends ) {
        sorted_blends.reserve( sorted_blends.size() + panes.size() );
    }
    result.instances.reserve( result.instances.size() + panes.size() );
    for( size_t i = 0; i < panes.size(); ++i ) {
        const auto &pane = panes[pane_order ? ( *pane_order )[i] : i];
        auto &index = pane_indices[static_cast<size_t>( pane.type )];
        if( !index ) {
            index = static_cast<Uint32>( result.geometry.indices.size() );
            const size_t first_vertex = result.geometry.vertices.size();
            using namespace fp3d_geometry;
            std::vector<draw_range> ranges;
            primitive_mesh_sink pane_sink( result.geometry, ranges );
            if( pane.type == pane_shape::skylight ) {
                pane_sink.begin( primitive::quads );
                floor_face( pane_sink, 0, 0, 0, *unit_uv, .5f );
                pane_sink.end();
            } else {
                const bool window = pane.type == pane_shape::window || pane.type == pane_shape::turned_window;
                const bool turned = pane.type == pane_shape::turned_window ||
                                    pane.type == pane_shape::turned_glass ||
                                    pane.type == pane_shape::turned_open_glass_in ||
                                    pane.type == pane_shape::turned_open_glass_out;
                const bool swing_in = pane.type == pane_shape::open_glass_in ||
                                      pane.type == pane_shape::turned_open_glass_in;
                const bool swing_out = pane.type == pane_shape::open_glass_out ||
                                       pane.type == pane_shape::turned_open_glass_out;
                pane_sink.normal( 0.f, 0.f, 1.f );
                window_face( pane_sink, unit_uv, window ? .42f : .44f, window ? .9f : .06f,
                             window ? 2.1f : fp3d_camera::floor_height - .08f );
                for( size_t i = first_vertex; i < result.geometry.vertices.size(); ++i ) {
                    auto &vertex = result.geometry.vertices[i];
                    if( swing_in || swing_out ) {
                        const float sign = swing_in ? 1.f : -1.f;
                        vertex.position = { -.45f, vertex.position[1],
                                            sign * ( .49f + vertex.position[0] * .88f ) };
                        vertex.normal = { -sign, 0.f, 0.f };
                    }
                    if( turned ) {
                        vertex.position = { vertex.position[2], vertex.position[1], -vertex.position[0] };
                        vertex.normal = { vertex.normal[2], vertex.normal[1], -vertex.normal[0] };
                    }
                }
            }
        }
        // Avatar draws can split at every depth, and Iris samples one light
        // per refractive pane. Keep those draws independent.
        const bool defer = sort_blends && !merge_avatar_blends &&
                           ( !pane.iris_material || pane.clear_glass );
        const auto instance = static_cast<Uint32>( result.instances.size() );
        if( !defer ) {
            result.instances.push_back( pane.instance );
        }
        if( sort_blends ) {
            sorted_blends.push_back( { blend_depth( pane.instance,
                pane.type == pane_shape::skylight ? 0.f : 1.5f ), { *index, 6, instance, 1 },
                defer ? &pane.instance : nullptr } );
            sorted_blends.back().draw.iris_glass_material = pane.iris_material;
            sorted_blends.back().draw.material_class = fp3d_iris::material_class::glass;
            sorted_blends.back().draw.clear_glass = pane.clear_glass;
            sorted_blends.back().draw.actor_roof_occluder = pane.type == pane_shape::skylight &&
                    pane.instance.tint[3] > 0.f;
        } else if( result.batches.size() > result.badge_end && !result.batches.back().resident &&
                   result.batches.back().first_index == *index ) {
            ++result.batches.back().instance_count;
        } else {
            result.batches.push_back( { *index, 6, instance, 1 } );
            result.batches.back().actor_roof_occluder = pane.type == pane_shape::skylight &&
                    pane.instance.tint[3] > 0.f;
        }
    }
    const auto blend_less = []( const sorted_blend &a, const sorted_blend &b ) {
        return a.depth > b.depth;
    };
    result.sorted_blend_begin = static_cast<Uint32>( result.batches.size() );
    if( merge_avatar_blends ) {
        result.sorted_blend_depths.reserve( sorted_blends.size() );
    }
    bool previous_pane = false;
    const auto emit_blend = [&]( const sorted_blend &part ) {
        if( !part.deferred_pane ) {
            previous_pane = false;
            result.batches.push_back( part.draw );
            if( merge_avatar_blends ) {
                result.sorted_blend_depths.push_back( part.depth );
            }
            return;
        }
        // Allocate in final blend order. A vehicle, sprite or other draw
        // between two identical panes must always break the run.
        const auto first = static_cast<Uint32>( result.instances.size() );
        result.instances.push_back( *part.deferred_pane );
        if( previous_pane ) {
            auto &last = result.batches.back();
            if( last.first_index == part.draw.first_index &&
                last.iris_glass_material == part.draw.iris_glass_material &&
                last.clear_glass == part.draw.clear_glass &&
                last.actor_roof_occluder == part.draw.actor_roof_occluder ) {
                ++last.instance_count;
                return;
            }
        }
        result.batches.push_back( part.draw );
        result.batches.back().first_instance = first;
        previous_pane = true;
    };
    if( cache_panes && sort_blends &&
        std::all_of( sorted_blends.begin(), sorted_blends.end(), []( const auto &part ) {
            return std::isfinite( part.depth );
        } ) ) {
        const auto next_pane = [&]( size_t ordinal ) -> const sorted_blend & {
            return sorted_blends[pane_blend_begin + ordinal];
        };
        result.pane_depth_order_reused = cache->pane_depths.update( panes.size(), [&]( size_t ordinal ) {
            return -next_pane( ordinal ).depth;
        } );
        std::stable_sort( sorted_blends.begin(), sorted_blends.begin() + pane_blend_begin, blend_less );
        const auto &glass = cache->pane_depths.ordinals();
        size_t dynamic = 0;
        size_t fixed = 0;
        // Other blends originally precede all panes at an equal depth. Panes
        // themselves keep the radial stage's order at an equal depth.
        while( dynamic < pane_blend_begin && fixed < glass.size() ) {
            const auto &pane = next_pane( glass[fixed] );
            if( blend_less( pane, sorted_blends[dynamic] ) ) {
                emit_blend( pane );
                ++fixed;
            } else {
                emit_blend( sorted_blends[dynamic++] );
            }
        }
        for( ; dynamic < pane_blend_begin; ++dynamic ) {
            emit_blend( sorted_blends[dynamic] );
        }
        for( ; fixed < glass.size(); ++fixed ) {
            emit_blend( next_pane( glass[fixed] ) );
        }
    } else {
        std::stable_sort( sorted_blends.begin(), sorted_blends.end(), blend_less );
        for( const auto &part : sorted_blends ) {
            emit_blend( part );
        }
    }
    result.batches.insert( result.batches.end(), blueprint_models.begin(), blueprint_models.end() );
    if( ( blueprint && !prepared_blueprint ) || target_outline || pickup_outline ) {
        using namespace fp3d_geometry;
        std::vector<draw_range> ranges;
        primitive_mesh_sink cue( result.geometry, ranges );
        const auto append_cue = [&]( Uint32 first, const std::array<float, 4> &tint ) {
            const auto count = static_cast<Uint32>( result.geometry.indices.size() ) - first;
            if( count ) {
                fp3d_gpu::mesh_instance instance;
                instance.offset[3] = 2.f;
                instance.tint = tint;
                result.batches.push_back( { first, count, static_cast<Uint32>( result.instances.size() ), 1 } );
                result.batches.back().material_class = fp3d_iris::material_class::presentation;
                result.instances.push_back( instance );
            }
        };
        if( blueprint && !prepared_blueprint ) {
            const Uint32 first = result.geometry.indices.size();
            const auto position = blueprint->position - scene.origin;
            const float x = position.x();
            const float y = position.z() * fp3d_camera::floor_height;
            const float z = position.y();
            const auto box = [&]( float px, float pz, float w, float d, float bottom, float top ) {
                box_faces( cue, px, pz, w, d, bottom, top, unit_uv, false,
                           static_cast<const fp3d_materials::furniture_uv *>( nullptr ), true );
            };
            cue.begin( primitive::quads );
            if( blueprint->vertical_hint ) {
                for( float side : { -.45f, .45f } ) {
                    box( x + side, z, .04f, .94f, y + .03f, y + .06f );
                    box( x, z + side, .94f, .04f, y + .03f, y + .06f );
                }
                const bool down = blueprint->vertical_hint < 0;
                box( x, z, .09f, .09f, y + ( down ? .5f : .18f ), y + ( down ? 1.15f : .83f ) );
                cue.end();
                cue.begin( primitive::triangles );
                const float tip = y + ( down ? .18f : 1.15f );
                const float base = y + ( down ? .5f : .83f );
                const std::array<std::array<float, 2>, 4> corners{{
                    { -.24f, -.24f }, { .24f, -.24f }, { .24f, .24f }, { -.24f, .24f }
                }};
                for( size_t i = 0; i < corners.size(); ++i ) {
                    cue.point( x, tip, z );
                    cue.point( x + corners[i][0], base, z + corners[i][1] );
                    const auto &next = corners[( i + 1 ) % corners.size()];
                    cue.point( x + next[0], base, z + next[1] );
                }
            } else if( blueprint->terrain && blueprint->terrain->is_ramp ) {
                auto plane = fp3d_ramp::plane( *blueprint->terrain, known_cell );
                plane.center += y + .025f;
                ramp_face( cue, x, z, *unit_uv, plane );
            } else {
                box( x, z, .94f, .94f, y + .025f, y + blueprint->height );
            }
            cue.end();
            append_cue( first, { blueprint->valid ? .15f : .95f, blueprint->valid ? .9f : .15f,
                                 .3f, .35f } );
        }
        const std::array<const fp3d_targeting::edge_outline *, 2> outlines{
            target_outline, pickup_outline ? &*pickup_outline : nullptr
        };
        for( const auto *outline : outlines ) {
            if( !outline ) {
                continue;
            }
            const Uint32 first = result.geometry.indices.size();
            const auto segment = [&]( std::array<float, 3> a, std::array<float, 3> b ) {
                constexpr float shift = .006f;
                for( auto *p : { &a, &b } ) {
                    const float x = ( *p )[0] - pose.eye.x;
                    const float y = ( *p )[1] - pose.eye.height;
                    const float z = ( *p )[2] - pose.eye.y;
                    const float scale = shift / std::max( .05f, std::hypot( x, y, z ) );
                    ( *p )[0] -= x * scale;
                    ( *p )[1] -= y * scale;
                    ( *p )[2] -= z * scale;
                }
                const auto ca = camera->transform( a[0], a[1], a[2] );
                const auto cb = camera->transform( b[0], b[1], b[2] );
                if( ca[3] < view.near_clip || cb[3] < view.near_clip ) { return; }
                const float dx = ( cb[0] / cb[3] - ca[0] / ca[3] ) * width;
                const float dy = ( cb[1] / cb[3] - ca[1] / ca[3] ) * height;
                const float len = std::hypot( dx, dy );
                if( len <= .0001f ) { return; }
                const float scale = 2.f * fp3d_camera::horizontal_tangent() / ( width * len );
                const std::array<float, 3> side{
                    ( -dy * sprite_view.right_x() + dx * sprite_view.up_x() ) * scale,
                    dx * sprite_view.up_y() * scale,
                    ( -dy * sprite_view.right_z() + dx * sprite_view.up_z() ) * scale
                };
                const auto emit = [&]( const std::array<float, 3> &p, float depth ) {
                    cue.point( p[0] + side[0] * depth, p[1] + side[1] * depth, p[2] + side[2] * depth );
                };
                emit( a, ca[3] );
                emit( b, cb[3] );
                emit( b, -cb[3] );
                emit( a, -ca[3] );
            };
            cue.begin( primitive::quads );
            for( const auto &edge : outline->segments ) { segment( edge[0], edge[1] ); }
            for( size_t i = 0; outline->segments.empty() && i < outline->corners.size(); ++i ) {
                const auto &a = outline->corners[i];
                const auto &b = outline->corners[( i + 1 ) % outline->corners.size()];
                segment( a, b );
                if( outline->height > 0 ) {
                    auto top_a = a;
                    auto top_b = b;
                    top_a[1] += outline->height;
                    top_b[1] += outline->height;
                    segment( top_a, top_b );
                    segment( a, top_a );
                }
            }
            cue.end();
            append_cue( first, outline->color );
        }
    }
    result.blend_end = static_cast<Uint32>( result.batches.size() );
    result.has_iris_glass = std::any_of( result.batches.begin() + result.badge_end, result.batches.end(),
    []( const batch &draw ) { return draw.iris_glass_material && !draw.clear_glass; } );
    // Blend the visibility layer from far to near while keeping roof depth.
    std::stable_sort( result.readable_actors.begin(), result.readable_actors.end(),
    [&]( const batch &a, const batch &b ) {
        return blend_depth( result.instances[a.first_instance], 0.f ) >
               blend_depth( result.instances[b.first_instance], 0.f );
    } );
    // Priority actor batches are recorded with their own depth attachment.
    if( result.instances.empty() && result.resident_instance_count == 0 ) {
        return std::nullopt;
    }
    return result;
}

using scene_pipelines = std::array<fp3d_gpu::textured_pipeline,
      static_cast<size_t>( fp3d_gpu::mesh_pass::count )>;

inline bool initialize_scene_pipelines( scene_pipelines &pipelines, SDL_GPUDevice *device,
                                        SDL_GPUShader *vs, SDL_GPUShader *fs,
                                        SDL_GPUTextureFormat format = fp3d_gpu::scene_target::color_format() )
{
    for( size_t i = 0; i < pipelines.size(); ++i ) {
        if( !pipelines[i].initialize( device, vs, fs, static_cast<fp3d_gpu::mesh_pass>( i ), format ) ) {
            return false;
        }
    }
    return true;
}

struct resources {
    SDL_GPUDevice *device;
    SDL_GPUShader *vs = nullptr, *fs = nullptr;
    SDL_GPUTransferBuffer *readback = nullptr;
    SDL_GPUFence *fence = nullptr;
    std::unique_ptr<fp3d_gpu::scene_target> target = std::make_unique<fp3d_gpu::scene_target>();
    fp3d_gpu::indexed_mesh mesh;
    fp3d_gpu::upload_buffer instances;
    fp3d_gpu::upload_buffer draw_commands;
    scene_pipelines pipelines;
    explicit resources( SDL_GPUDevice *d ) : device( d ) {}
    ~resources() {
        // Isolated one-shot QA only. Real frame slots must retire by fence.
        SDL_WaitForGPUIdle( device );
        for( auto &pipeline : pipelines ) {
            pipeline.reset();
        }
        mesh.reset();
        instances.reset();
        draw_commands.reset();
        target.reset();
        if( readback ) SDL_ReleaseGPUTransferBuffer( device, readback );
        if( fence ) SDL_ReleaseGPUFence( device, fence );
        if( vs ) SDL_ReleaseGPUShader( device, vs );
        if( fs ) SDL_ReleaseGPUShader( device, fs );
    }
};
inline SDL_GPUShader *shader( SDL_GPUDevice *device, const unsigned char *code,
                             std::size_t size, bool vertex, Uint32 uniforms, Uint32 samplers )
{
    return fp3d_gpu::dxbc_shader( device, code, size, vertex, uniforms, samplers );
}

inline bool stage_instances( SDL_GPUDevice *device,
                             const std::vector<fp3d_gpu::mesh_instance> &stream,
                             fp3d_gpu::upload_buffer &buffer, bool retain )
{
    if( stream.empty() ) {
        return true;
    }
    if( stream.size() > SDL_MAX_UINT32 / sizeof( fp3d_gpu::mesh_instance ) ) {
        return SDL_SetError( "Invalid FP3D terrain instance count" );
    }
    const auto bytes = static_cast<Uint32>( stream.size() * sizeof( fp3d_gpu::mesh_instance ) );
    return buffer.reserve( device, bytes, SDL_GPU_BUFFERUSAGE_VERTEX | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ ) &&
           ( retain ? buffer.stage_delta( stream.data(), bytes ) : buffer.stage( stream.data(), bytes ) );
}

inline bool stage_resident_instances( SDL_GPUDevice *device, const prepared_world &world,
                                      fp3d_gpu::upload_buffer &buffer )
{
    if( world.resident_instance_count == 0 ) {
        return true;
    }
    constexpr Uint32 instance_bytes = sizeof( fp3d_gpu::mesh_instance );
    constexpr Uint32 page_bytes = terrain_index::instance_pages::page_size * instance_bytes;
    const auto *pages = world.resident_pages.get();
    const auto head = static_cast<Uint32>( pages ? pages->size() * instance_bytes : 0 );
    const auto tail = static_cast<Uint32>( world.resident_instances.size() * instance_bytes );
    return buffer.reserve( device, head + tail, SDL_GPU_BUFFERUSAGE_VERTEX | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,
                           resident_instance_buffer_limit ) &&
           buffer.stage_delta_parts( pages ? pages->data() : nullptr,
                                     { head, page_bytes, world.resident_page_revision, true, world.resident_page_revision },
                                     world.resident_instances.data(), tail );
}

inline bool stage_draws( SDL_GPUDevice *device, const prepared_world &world,
                         fp3d_gpu::upload_buffer &draw_commands,
                         std::vector<SDL_GPUIndexedIndirectDrawCommand> *retained_commands = nullptr,
                         bool occlusion_input = false )
{
    if( world.batches.empty() ||
        world.batches.size() > SDL_MAX_UINT32 / sizeof( SDL_GPUIndexedIndirectDrawCommand ) ) {
        return SDL_SetError( "Invalid FP3D draw command count" );
    }
    std::vector<SDL_GPUIndexedIndirectDrawCommand> temporary_commands;
    auto &commands = retained_commands ? *retained_commands : temporary_commands;
    commands.clear();
    commands.reserve( world.batches.size() );
    for( const auto &group : world.batches ) {
        commands.push_back( { group.index_count, group.instance_count, group.first_index,
                              0, group.first_instance } );
    }
    const auto command_bytes = static_cast<Uint32>(
                                   commands.size() * sizeof( SDL_GPUIndexedIndirectDrawCommand ) );
    const auto usage = SDL_GPU_BUFFERUSAGE_INDIRECT |
                       ( occlusion_input ? SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ : 0u );
    if( !draw_commands.reserve( device, command_bytes, usage ) ||
        !( retained_commands ? draw_commands.stage_trimmed( commands.data(), command_bytes ) :
           draw_commands.stage( commands.data(), command_bytes ) ) ) {
        return false;
    }
    return true;
}

namespace terrain_compute = fp3d_gpu::terrain_compute;

struct terrain_compute_inputs {
    std::vector<terrain_compute::cell> cells;
    std::vector<terrain_compute::model> models;
    std::vector<terrain_compute::block> blocks;
    std::vector<Uint32> draw_indices;
};

inline terrain_compute_inputs prepare_terrain_compute( const prepared_world &world )
{
    terrain_compute_inputs result;
    if( !world.resident_pages || !world.resident_geometry ) {
        return result;
    }
    const auto &pages = *world.resident_pages;
    for( Uint32 i = 0; i < world.opaque_batches && result.blocks.size() < terrain_compute::max_blocks; ++i ) {
        const auto &draw = world.batches[i];
        if( !draw.resident || !draw.paged_instances || !draw.instance_count ||
            draw.instance_count > terrain_compute::cells_per_block || draw.first_instance >= pages.size() ||
            draw.instance_count > pages.size() - draw.first_instance ) {
            continue;
        }
        const auto &sample = pages[draw.first_instance];
        const auto first = pages.begin() + draw.first_instance;
        const auto end = first + draw.instance_count;
        if( !std::all_of( first, end, [&]( const fp3d_gpu::mesh_instance &item ) {
            return item.uv_rect == sample.uv_rect && item.offset[3] == sample.offset[3] &&
                   std::isfinite( item.offset[0] ) && std::isfinite( item.offset[1] ) &&
                   std::isfinite( item.offset[2] );
        } ) ) {
            continue;
        }
        const auto model = terrain_compute::make_model( *world.resident_geometry, draw.first_index,
                           draw.index_count, sample.uv_rect, sample.offset[3] );
        if( !model ) {
            continue;
        }
        const auto first_cell = static_cast<Uint32>( result.cells.size() );
        for( auto instance = first; instance != end; ++instance ) {
            const auto &p = instance->offset;
            result.cells.push_back( { { p[0], p[1], p[2] }, 0, instance->tint } );
        }
        result.blocks.push_back( *terrain_compute::make_block( result.cells, first_cell, draw.instance_count,
                                 *model, static_cast<Uint32>( result.models.size() ), world.material_revision ) );
        result.models.push_back( *model );
        result.draw_indices.push_back( i );
    }
    return result;
}

class terrain_compute_input_cache
{
    public:
        bool reuse_or_rebuild( const prepared_world &world ) {
            const auto end = world.batches.begin() + world.opaque_batches;
            const auto same_candidate = []( const batch &a, const batch &b ) {
                const bool eligible_a = a.resident && a.paged_instances;
                const bool eligible_b = b.resident && b.paged_instances;
                return eligible_a == eligible_b &&
                       ( !eligible_a ||
                         ( a.first_index == b.first_index && a.index_count == b.index_count &&
                           a.first_instance == b.first_instance && a.instance_count == b.instance_count ) );
            };
            if( world.resident_page_revision && world.resident_page_revision == pages_ &&
                world.resident_geometry == geometry_ && world.material_revision == material_revision_ &&
                std::equal( world.batches.begin(), end, opaque_.begin(), opaque_.end(), same_candidate ) ) {
                return true;
            }
            inputs_ = prepare_terrain_compute( world );
            pages_ = world.resident_page_revision;
            geometry_ = world.resident_geometry;
            material_revision_ = world.material_revision;
            opaque_.assign( world.batches.begin(), end );
            return false;
        }

        const terrain_compute_inputs &inputs() const {
            return inputs_;
        }

    private:
        std::shared_ptr<const fp3d_gpu::instance_page_revision> pages_;
        std::shared_ptr<const fp3d_geometry::mesh> geometry_;
        unsigned material_revision_ = 0;
        std::vector<batch> opaque_;
        terrain_compute_inputs inputs_;
};

inline std::array<terrain_compute::vec4, 6> terrain_compute_planes( const prepared_world &world )
{
    auto anchored = world.camera;
    for( size_t row = 0; row < 4; ++row ) {
        const auto start = row * 4;
        for( size_t axis = 0; axis < 3; ++axis ) {
            anchored.elements[start + 3] += world.camera.elements[start + axis] * world.resident_to_scene[axis];
        }
    }
    return terrain_compute::clip_planes( anchored );
}

struct compute_draws {
    SDL_GPUBuffer *instances;
    SDL_GPUBuffer *commands;
    const std::vector<Uint32> &indices;
};

struct world_meshes {
    const fp3d_gpu::indexed_mesh &dynamic;
    const fp3d_gpu::indexed_mesh *resident = nullptr;
    std::array<float, 3> resident_to_scene{};
    SDL_GPUBuffer *dynamic_instances = nullptr;
    SDL_GPUBuffer *resident_instances = nullptr;

    void bind_instances( SDL_GPURenderPass *pass, bool use_resident ) const {
        if( auto *buffer = use_resident ? resident_instances : dynamic_instances ) {
            const SDL_GPUBufferBinding binding{ buffer, 0 };
            SDL_BindGPUVertexBuffers( pass, 1, &binding, 1 );
        }
    }

    void vertex_constants( SDL_GPUCommandBuffer *cmd, const fp3d_gpu_camera_math::matrix4 &matrix,
                           const fp3d_gpu::directional_light &light, bool use_resident ) const {
        fp3d_gpu::vertex_uniforms uniforms{ matrix, light };
        if( use_resident ) {
            std::copy( resident_to_scene.begin(), resident_to_scene.end(),
                       uniforms.light.direct_and_padding.begin() + 1 );
        }
        SDL_PushGPUVertexUniformData( cmd, 0, &uniforms, sizeof( uniforms ) );
    }

    fp3d_gpu::indexed_draw indexed_draw_for( const batch &entry ) const {
        const auto *mesh = entry.resident ? resident : &dynamic;
        auto *instances = entry.resident ? resident_instances : dynamic_instances;
        fp3d_gpu::indexed_draw draw{ mesh, entry.first_index, entry.index_count, entry.first_instance,
                                    entry.instance_count, instances };
        draw.compute_readable_geometry = instances != nullptr;
        return draw;
    }

    bool draw( SDL_GPURenderPass *pass, const batch &entry ) const {
        return indexed_draw_for( entry ).record( pass );
    }

    bool draw_indirect( SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass, SDL_GPUBuffer *commands,
                        const std::vector<batch> &batches, Uint32 first, Uint32 count,
                        const fp3d_gpu_camera_math::matrix4 &matrix,
                        const fp3d_gpu::directional_light &light = {} ) const {
        const Uint32 end = first + count;
        bool anchored = false;
        while( first < end ) {
            const bool use_resident = batches[first].resident;
            Uint32 next = first + 1;
            while( next < end && batches[next].resident == use_resident ) {
                ++next;
            }
            if( anchored != use_resident ) {
                vertex_constants( cmd, matrix, light, use_resident );
                anchored = use_resident;
            }
            bind_instances( pass, use_resident );
            const auto *mesh = use_resident ? resident : &dynamic;
            if( !mesh || !mesh->draw_indirect( pass, commands, next - first,
                                               first * sizeof( SDL_GPUIndexedIndirectDrawCommand ) ) ) {
                return false;
            }
            first = next;
        }
        return true;
    }

    bool draw_opaque( SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass, SDL_GPUBuffer *commands,
                      const prepared_world &world, const compute_draws &compute, Uint32 first,
                      Uint32 end ) const {
        size_t i = first == 0 ? 0 : std::lower_bound( compute.indices.begin(), compute.indices.end(),
                   first ) - compute.indices.begin();
        while( i < compute.indices.size() && compute.indices[i] < end ) {
            const Uint32 start = compute.indices[i];
            if( !draw_indirect( cmd, pass, commands, world.batches, first, start - first,
                               world.camera, world.base_light ) ) {
                return false;
            }
            const auto begin = i++;
            first = start + 1;
            while( first < end && i < compute.indices.size() && compute.indices[i] == first ) {
                ++i;
                ++first;
            }
            vertex_constants( cmd, world.camera, world.base_light, true );
            const SDL_GPUBufferBinding binding{ compute.instances, 0 };
            SDL_BindGPUVertexBuffers( pass, 1, &binding, 1 );
            if( !resident || !resident->draw_indirect( pass, compute.commands, static_cast<Uint32>( i - begin ),
                    begin * sizeof( SDL_GPUIndexedIndirectDrawCommand ) ) ) {
                return false;
            }
            vertex_constants( cmd, world.camera, world.base_light, false );
        }
        return draw_indirect( cmd, pass, commands, world.batches, first, end - first,
                              world.camera, world.base_light );
    }
};

struct water_geometry_draw {
    fp3d_gpu::indexed_draw draw;
    std::array<float, 3> anchor_to_scene;
    reflective_surface surface;
    std::optional<std::uint32_t> iris_light;
    std::optional<int> iris_water_material;
};

inline bool is_water( reflective_surface surface )
{
    return surface == reflective_surface::water_shallow || surface == reflective_surface::water_deep;
}

inline tripoint_abs_ms iris_light_cell( const std::array<float, 4> &point,
                                        const std::array<float, 3> &anchor, const tripoint_abs_ms &origin )
{
    return origin + tripoint_rel_ms( static_cast<int>( std::floor( point[0] + anchor[0] ) ),
                                    static_cast<int>( std::floor( point[2] + anchor[2] ) ),
                                    static_cast<int>( std::lround( ( point[1] + anchor[1] ) / fp3d_camera::floor_height ) ) );
}

inline std::uint8_t iris_light_at( const tripoint_abs_ms &position,
                                   const fp3d_iris::block_light_levels &block,
                                   const fp3d_iris::block_light_levels &sky )
{
    return static_cast<std::uint8_t>( fp3d_iris::light_level_at( block, position ) |
                                     ( fp3d_iris::light_level_at( sky, position ) << 4 ) );
}

// The draw mode is a uniform; using it for the receiver type leaves all 64
// instance bits available to hold two precise four-corner lightmaps.
inline Uint32 iris_surface_draw_mode( const batch &draw )
{
    if( draw.iris_landscape_exterior ) {
        return 0u;
    }
    const Uint32 mode = draw.iris_wall_face_light ? 2u : draw.iris_slab_face_light ? 1u : 0u;
    return mode | ( mode && draw.iris_overhead_occluded ? 4u : 0u );
}

// +/-X, +/-Z, +Y, -Y light bytes; then four 2-bit lateral gradients
// per channel. Only two directly adjacent, already lit neighbours can
// smooth a face. This avoids reading diagonal light around a sealed corner.
inline Uint64 iris_wall_surface_lights( const tripoint_abs_ms &cell,
        const fp3d_iris::block_light_levels &block, const fp3d_iris::block_light_levels &sky )
{
    const Uint32 base = iris_light_at( cell, block, sky );
    const std::array<tripoint_rel_ms, 6> faces{{
        { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }
    }};
    const auto slope = []( Uint32 center, Uint32 negative, Uint32 positive ) {
        if( !center || !negative || !positive ) {
            return 0u;
        }
        const int difference = static_cast<int>( positive ) - static_cast<int>( negative );
        return difference >= 3 ? 1u : difference <= -3 ? 2u : 0u;
    };
    Uint64 result = 0;
    for( size_t i = 0; i < faces.size(); ++i ) {
        const auto neighbour = cell + faces[i];
        const auto actual = iris_light_at( neighbour, block, sky );
        const Uint32 lamp = i == 5 ? actual & 15u : std::max<Uint32>( base & 15u, actual & 15u );
        const Uint32 natural = i == 5 ? actual >> 4u : std::max<Uint32>( base >> 4u, actual >> 4u );
        result |= static_cast<Uint64>( lamp | ( natural << 4u ) ) << ( 8u * i );
        if( i < 4 ) {
            const auto axis = i < 2 ? tripoint_rel_ms::south : tripoint_rel_ms::east;
            const auto before = iris_light_at( neighbour - axis, block, sky );
            const auto after = iris_light_at( neighbour + axis, block, sky );
            const auto sky_slope = slope( actual >> 4u, before >> 4u, after >> 4u );
            const auto lamp_slope = slope( actual & 15u, before & 15u, after & 15u );
            result |= static_cast<Uint64>( sky_slope ) << ( 48u + 2u * i );
            result |= static_cast<Uint64>( lamp_slope ) << ( 56u + 2u * i );
        }
    }
    return result;
}

// Four full two-channel corner samples for each side, NW/NE/SW/SE.
// Tops only use their own storey; undersides only use the room/air below.
inline Uint32 iris_slab_corners( const tripoint_abs_ms &center,
        const fp3d_iris::block_light_levels &block, const fp3d_iris::block_light_levels &sky )
{
    const Uint32 light = iris_light_at( center, block, sky );
    if( light == 0 ) {
        return 0;
    }
    const auto smooth_channel = []( Uint32 base, Uint32 x, Uint32 z, Uint32 diagonal ) {
        if( base == 0 ) {
            return 0u;
        }
        diagonal = x && z && diagonal ? diagonal : base;
        return ( base + ( x ? x : base ) + ( z ? z : base ) + diagonal + 2u ) / 4u;
    };
    std::array<Uint32, 2> east_west{};
    std::array<Uint32, 2> north_south{};
    for( int i = 0; i < 2; ++i ) {
        east_west[i] = iris_light_at( center + tripoint_rel_ms( 2 * i - 1, 0, 0 ), block, sky );
        north_south[i] = iris_light_at( center + tripoint_rel_ms( 0, 2 * i - 1, 0 ), block, sky );
    }
    Uint32 corners = 0;
    for( int z = 0; z < 2; ++z ) {
        for( int x = 0; x < 2; ++x ) {
            const Uint32 diagonal = iris_light_at(
                                        center + tripoint_rel_ms( 2 * x - 1, 2 * z - 1, 0 ), block, sky );
            const Uint32 lamp = smooth_channel( light & 15u, east_west[x] & 15u,
                                                north_south[z] & 15u, diagonal & 15u );
            const Uint32 daylight = smooth_channel( light >> 4u, east_west[x] >> 4u,
                                                    north_south[z] >> 4u, diagonal >> 4u );
            corners |= ( lamp | ( daylight << 4u ) ) << ( 8 * ( z * 2 + x ) );
        }
    }
    return corners;
}

inline Uint64 iris_slab_surface_lights( const tripoint_abs_ms &cell,
        const fp3d_iris::block_light_levels &block, const fp3d_iris::block_light_levels &sky )
{
    return iris_slab_corners( cell, block, sky ) |
           ( static_cast<Uint64>( iris_slab_corners( cell + tripoint_rel_ms::below, block, sky ) ) << 32u );
}
inline std::uint32_t iris_water_corner_lights( const tripoint_abs_ms &center,
        const fp3d_iris::block_light_levels &block, const fp3d_iris::block_light_levels &sky )
{
    std::array<std::array<std::uint8_t, 3>, 3> cells;
    for( int y = 0; y < 3; ++y ) {
        for( int x = 0; x < 3; ++x ) {
            cells[y][x] = iris_light_at( center + tripoint_rel_ms( x - 1, y - 1, 0 ), block, sky );
        }
    }
    // Each physical corner shares the same four samples across adjacent tiles.
    // The four bytes follow the water quad's local UV corner order.
    std::uint32_t packed = 0;
    for( unsigned corner = 0; corner < 4; ++corner ) {
        const unsigned x = corner % 2;
        const unsigned y = corner / 2;
        unsigned block_sum = 0;
        unsigned sky_sum = 0;
        for( const auto light : { cells[y][x], cells[y][x + 1], cells[y + 1][x], cells[y + 1][x + 1] } ) {
            block_sum += light & 15;
            sky_sum += light >> 4;
        }
        const auto light = ( ( block_sum + 2 ) / 4 ) | ( ( ( sky_sum + 2 ) / 4 ) << 4 );
        packed |= light << ( 8 * corner );
    }
    return packed;
}

inline void assign_iris_water_lights( prepared_world &world, const tripoint_abs_ms &origin,
                                      const fp3d_iris::block_light_levels &block,
                                      const fp3d_iris::block_light_levels &sky )
{
    for( auto &entry : world.reflective_batches ) {
        if( !is_water( entry.surface ) ) {
            continue;
        }
        const auto &draw = entry.draws;
        const auto &stream = draw.resident ? world.resident_instances : world.instances;
        const size_t prefix = draw.resident && world.resident_pages ? world.resident_pages->size() : 0;
        entry.iris_lights.clear();
        if( draw.paged_instances || draw.first_instance < prefix ) {
            continue;
        }
        const size_t begin = draw.first_instance - prefix;
        if( begin > stream.size() || draw.instance_count > stream.size() - begin ) {
            continue;
        }
        const auto anchor = draw.resident ? world.resident_to_scene : std::array<float, 3>{};
        entry.iris_lights.reserve( draw.instance_count );
        for( size_t index = begin; index < begin + draw.instance_count; ++index ) {
            const auto cell = iris_light_cell( stream[index].offset, anchor, origin );
            entry.iris_lights.push_back( iris_water_corner_lights( cell, block, sky ) );
        }
    }
}

inline void assign_iris_glass_lights( prepared_world &world, const tripoint_abs_ms &origin,
                                     const fp3d_iris::block_light_levels &block,
                                     const fp3d_iris::block_light_levels &sky )
{
    for( Uint32 i = world.badge_end; i < world.blend_end; ++i ) {
        auto &draw = world.batches[i];
        if( !draw.iris_glass_material || draw.clear_glass ) {
            continue;
        }
        auto position = world.instances[draw.first_instance].offset;
        if( draw.shadow_caster == iris_caster::entity ) {
            // Vehicle panes have world-space vertices and a shared material instance.
            const auto &a = world.geometry.vertices[world.geometry.indices[draw.first_index]].position;
            const auto &b = world.geometry.vertices[world.geometry.indices[draw.first_index + 2]].position;
            for( size_t axis = 0; axis < a.size(); ++axis ) {
                position[axis] += ( a[axis] + b[axis] ) / 2.f;
            }
        }
        draw.iris_glass_light = iris_light_at( iris_light_cell( position, {}, origin ), block, sky );
    }
}

// Shared by CPU fallback and the compute job descriptors.
inline Uint32 iris_visibility_tint_gain()
{
    constexpr float visibility = occluded_terrain_tint / visible_terrain_tint;
    static const auto bits = static_cast<Uint32>( std::lround(
            ( ( 1.055f * std::pow( visibility, 1.f / 2.4f ) - .055f ) / visibility - 1.f ) *
            4096.f ) ) << 8;
    return bits;
}

inline bool iris_needs_instance_light( const batch &draw )
{
    return draw.iris_terrain_material || draw.iris_model_id || draw.iris_basic;
}

inline bool stage_resident_iris_compute( SDL_GPUDevice *device,
        fp3d_iris::resident_light_compute &compute, const prepared_world &world,
        const tripoint_abs_ms &origin, const fp3d_iris::light_volume_snapshot &volume )
{
    const size_t prefix = world.resident_pages ? world.resident_pages->size() : 0;
    const size_t stream_count = prefix + world.resident_instances.size();
    if( !world.resident_instance_count || !stream_count || stream_count > SDL_MAX_UINT32 ||
        !world.resident_geometry ) {
        return false;
    }
    const Uint32 count = static_cast<Uint32>( stream_count );
    std::vector<fp3d_iris::light_job> jobs;
    for( size_t i = 0; i < world.opaque_batches; ++i ) {
        const auto &draw = world.batches[i];
        if( !draw.resident || !iris_needs_instance_light( draw ) ) {
            continue;
        }
        const size_t begin = draw.paged_instances ? 0 : prefix;
        const size_t end = draw.paged_instances ? prefix : stream_count;
        if( draw.first_instance < begin || draw.first_instance >= end ||
            draw.instance_count > end - draw.first_instance ) {
            return false;
        }
        const Uint32 mode = ( draw.iris_landscape_exterior ? 1u : 0u ) |
                            ( draw.iris_wall_face_light ? 2u : 0u ) |
                            ( draw.iris_overhead_occluded ? 4u : 0u ) |
                            ( draw.iris_slab_face_light ? 8u : 0u );
        const Uint32 tint = draw.iris_overhead_occluded ? iris_visibility_tint_gain() : 0u;
        for( Uint32 first = 0; first < draw.instance_count; ) {
            const Uint32 size = std::min<Uint32>( 64, draw.instance_count - first );
            jobs.push_back( { draw.first_instance + first, size, mode, tint } );
            first += size;
        }
    }
    const auto &base = volume.bounds.origin;
    const std::array<std::int64_t, 3> delta{
        std::int64_t( origin.x() ) - base.x(), std::int64_t( origin.y() ) - base.y(),
        std::int64_t( origin.z() ) - base.z()
    };
    for( const auto value : delta ) {
        if( value < std::numeric_limits<std::int32_t>::min() ||
            value > std::numeric_limits<std::int32_t>::max() ) {
            return false;
        }
    }
    const auto &extent = volume.bounds.extent;
    const auto &anchor = world.resident_to_scene;
    const fp3d_iris::light_compute_uniforms uniforms{
        { static_cast<std::int32_t>( delta[0] ), static_cast<std::int32_t>( delta[1] ),
          static_cast<std::int32_t>( delta[2] ), 0 },
        { extent[0], extent[1], extent[2], 0 },
        { anchor[0], anchor[1], anchor[2], fp3d_camera::floor_height }
    };
    return compute.stage( device, volume, std::move( jobs ), count, uniforms );
}

inline Uint32 iris_player_receiver_lights( const prepared_world &world, const tripoint_abs_ms &cell,
        const fp3d_iris::block_light_levels &block, const fp3d_iris::block_light_levels &sky )
{
    const auto &weights = world.vrm_receiver_weights;
    std::array<Uint32, 4> body_columns{};
    std::array<Uint32, 4> foot_columns{};
    std::array<Uint32, 4> head_columns{};
    for( size_t i = 0; i < weights.size(); ++i ) {
        if( weights[i] <= 0.f ) {
            continue;
        }
        const auto &column = world.vrm_receivers[i];
        const auto &position = world.vrm_has_receiver_columns ? column.position : cell;
        const Uint32 body_light = iris_light_at( position, block, sky );
        body_columns[i] = body_light;
        const auto sample = [&]( const tripoint_abs_ms &neighbour, bool open, float height ) {
            int local = body_light & 15u;
            int daylight = body_light >> 4u;
            if( open ) {
                local = ( local * 2 + fp3d_iris::light_level_at( block, neighbour ) + 1 ) / 3;
                daylight = ( daylight * 2 + fp3d_iris::light_level_at( sky, neighbour ) + 1 ) / 3;
            }
            if( i == 0 && world.vrm_local_light_height ) {
                const float separation = std::min( 2.f, std::abs( height - *world.vrm_local_light_height ) );
                local = std::max( 0, local - static_cast<int>( std::lround( separation * 2.f ) ) );
            }
            return static_cast<Uint32>( local | ( daylight << 4 ) );
        };
        foot_columns[i] = sample( position + tripoint_rel_ms::below, column.open_below, .15f );
        head_columns[i] = sample( position + tripoint_rel_ms::above, column.open_above, 1.65f );
    }
    const Uint32 body = fp3d_iris::blend_avatar_receiver( weights, body_columns );
    const Uint32 feet = fp3d_iris::blend_avatar_receiver( weights, foot_columns );
    const Uint32 head = fp3d_iris::blend_avatar_receiver( weights, head_columns );
    return feet == body && head == body ? body : 0x20000000u | ( head << 16 ) | ( feet << 8 ) | body;
}

inline void assign_iris_terrain_lights( prepared_world &world, const tripoint_abs_ms &origin,
        const fp3d_iris::block_light_levels &block, const fp3d_iris::block_light_levels &sky )
{
    if( world.vrm_player_position ) {
        world.vrm_player_light = iris_player_receiver_lights( world, origin, block, sky );
    }
    const auto tint_gain_bits = iris_visibility_tint_gain();
    for( auto &stream : world.iris_terrain_lights ) {
        stream.clear();
    }
    if( world.view_item ) {
        // Packs without a hand program use their entity shader and its light stream.
        auto &lights = world.iris_terrain_lights[0];
        lights.resize( world.view_item->first_instance + 1 );
        lights.back() = world.vrm_player_light & 0xffu;
    }
    for( size_t index = 0; index < world.opaque_batches; ++index ) {
        const auto &draw = world.batches[index];
        if( !iris_needs_instance_light( draw ) ||
            ( world.iris_gpu_resident_lights && draw.resident ) ||
            ( draw.paged_instances && !world.resident_pages ) ) {
            continue;
        }
        const auto &instances = draw.paged_instances ? *world.resident_pages :
                                draw.resident ? world.resident_instances : world.instances;
        const size_t prefix = draw.resident && !draw.paged_instances && world.resident_pages ?
                              world.resident_pages->size() : 0;
        const size_t first = draw.first_instance;
        if( first < prefix || first - prefix > instances.size() ||
            draw.instance_count > instances.size() - ( first - prefix ) ) {
            continue;
        }
        const size_t end = first + draw.instance_count;
        auto &lights = world.iris_terrain_lights[draw.resident];
        lights.resize( std::max( lights.size(), end ) );
        const auto anchor = draw.resident ? world.resident_to_scene : std::array<float, 3>{};
        const auto tint_gain = draw.iris_overhead_occluded ? tint_gain_bits : 0u;
        if( draw.iris_held_prop && world.vrm_player_position ) {
            // The low byte is the avatar's blended torso sky/block light.
            std::fill( lights.begin() + first, lights.begin() + end, world.vrm_player_light & 0xffu );
            continue;
        }
        if( draw.iris_landscape_exterior ) {
            std::fill( lights.begin() + first, lights.begin() + end,
                       ( static_cast<Uint32>( fp3d_iris::max_block_light ) << 4 ) | tint_gain );
            continue;
        }
        for( size_t i = first; i < end; ++i ) {
            auto cell = iris_light_cell( instances[i - prefix].offset, anchor, origin );
            if( !draw.resident && !world.iris_vehicle_instances.empty() ) {
                const auto vehicle = world.iris_vehicle_instances.find( static_cast<Uint32>( i ) );
                if( vehicle != world.iris_vehicle_instances.end() ) {
                    cell = vehicle->second.origin;
                }
            }
            // Missing local sky samples are zero for real indoor cells,
            // but not for explicitly outdoor LOD geometry. Its roofs, facade
            // and vegetation receive open-sky lightmap coordinates. The pack
            // still computes night, weather, sun angle and shadowing itself.
            lights[i] = draw.iris_wall_face_light ?
                        iris_wall_surface_lights( cell, block, sky ) :
                        draw.iris_slab_face_light ?
                        iris_slab_surface_lights( cell, block, sky ) :
                        iris_light_at( cell, block, sky ) | tint_gain;
        }
    }
}

inline bool stage_iris_terrain_lights( SDL_GPUDevice *device,
                                      const std::vector<Uint64> &lights, fp3d_gpu::upload_buffer &buffer )
{
    if( lights.empty() ) {
        return true;
    }
    if( lights.size() > SDL_MAX_UINT32 / sizeof( Uint64 ) ) {
        return SDL_SetError( "Iris terrain light stream exceeds the GPU buffer limit" );
    }
    const Uint32 bytes = lights.size() * sizeof( Uint64 );
    return buffer.reserve( device, bytes, SDL_GPU_BUFFERUSAGE_VERTEX ) &&
           buffer.stage_delta( lights.data(), bytes );
}

// Borrow only the visible native water batches. Call after the frame's instance
// offsets have been finalized and consume before the frame's meshes retire.
inline std::vector<water_geometry_draw> collect_water_geometry( const prepared_world &world,
        const world_meshes &meshes, bool skip_horizons = false )
{
    std::vector<water_geometry_draw> result;
    for( const auto &entry : world.reflective_batches ) {
        if( !is_water( entry.surface ) || ( skip_horizons && entry.draws.horizons ) ) {
            continue;
        }
        const auto anchor = entry.draws.resident ? meshes.resident_to_scene : std::array<float, 3>{};
        if( entry.iris_lights.empty() ) {
            result.push_back( { meshes.indexed_draw_for( entry.draws ), anchor, entry.surface, std::nullopt, entry.iris_water_material } );
            continue;
        }
        // Preserve native instance order and keep equal light levels in a single draw.
        for( size_t first = 0; first < entry.iris_lights.size(); ) {
            const auto light = entry.iris_lights[first];
            size_t end = first + 1;
            while( end < entry.iris_lights.size() && entry.iris_lights[end] == light ) {
                ++end;
            }
            auto draw = entry.draws;
            draw.first_instance += first;
            draw.instance_count = end - first;
            result.push_back( { meshes.indexed_draw_for( draw ), anchor, entry.surface, light, entry.iris_water_material } );
            first = end;
        }
    }
    return result;
}

// Use the pack's water material ID and preserve each native batch's anchor.
// The caller supplies lightmap coordinates and decides which missing declared
// frame constants are safe to leave at zero for the selected pack.
struct water_draw_binding {
    std::vector<std::string> missing;
    std::string error;
    unsigned water_instances = 0;
};

inline fp3d_iris::uniform_values iris_camera_uniforms(
    const fp3d_gpu_camera_math::matrix4 &clip_from_world, float near_plane, float far_plane )
{
    const auto &clip = clip_from_world.elements;
    const float x = std::hypot( clip[0], clip[1], clip[2] );
    const float y = std::hypot( clip[4], clip[5], clip[6] );
    if( x <= 0.f || y <= 0.f || near_plane <= 0.f || far_plane <= near_plane ) {
        return {};
    }
    // Pack matrices are camera-relative, and pack screen UV follows the
    // top-to-bottom layout of the SDL attachments. The vertex wrapper
    // restores SDL clip-space Y and depth when rasterizing native geometry.
    std::vector<float> view( 16 ), inverse_view( 16 );
    std::vector<float> camera_offset( 3 );
    view[15] = inverse_view[15] = 1.f;
    for( int col = 0; col < 4; ++col ) {
        view[col * 4] = clip[col] / x;
        view[col * 4 + 1] = clip[col + 4] / y;
        view[col * 4 + 2] = -clip[col + 12];
    }
    for( int row = 0; row < 3; ++row ) {
        for( int col = 0; col < 3; ++col ) {
            const float rotation = view[row * 4 + col];
            inverse_view[col * 4 + row] = rotation;
            camera_offset[row] -= rotation * view[12 + col];
        }
    }
    std::fill( view.begin() + 12, view.begin() + 15, 0.f );
    const float c = -( far_plane + near_plane ) / ( far_plane - near_plane );
    const float d = -2.f * far_plane * near_plane / ( far_plane - near_plane );
    return {
        { "gbufferModelView", std::move( view ) },
        { "gbufferModelViewInverse", std::move( inverse_view ) },
        { "cata_iris_camera_offset", std::move( camera_offset ) },
        { "gbufferProjection", std::vector<float>{ x, 0, 0, 0, 0, -y, 0, 0, 0, 0, c, -1, 0, 0, d, 0 } },
        { "gbufferProjectionInverse", std::vector<float>{ 1.f / x, 0, 0, 0, 0, -1.f / y, 0, 0,
                  0, 0, 0, 1.f / d, 0, 0, -1, c / d } },
        { "near", std::vector<float>{ near_plane } },
        { "far", std::vector<float>{ far_plane } }
    };
}

// Split the jitter from the view basis, in the pack's flipped-Y projection.
inline void apply_iris_raster_jitter( fp3d_iris::uniform_values &values,
        const std::array<float, 2> &jitter, Uint32 width, Uint32 height,
        const char *projection_name, const char *inverse_name = nullptr )
{
    const auto it = values.find( projection_name );
    auto *projection = it == values.end() ? nullptr : std::get_if<std::vector<float>>( &it->second );
    if( !projection || projection->size() != 16 || !width || !height ) {
        return;
    }
    ( *projection )[8] = -2.f * jitter[0] / width;
    ( *projection )[9] = -2.f * jitter[1] / height;
    if( inverse_name ) {
        const auto iv = values.find( inverse_name );
        auto *inverse = iv == values.end() ? nullptr : std::get_if<std::vector<float>>( &iv->second );
        if( inverse && inverse->size() == 16 ) {
            ( *inverse )[12] = ( *inverse )[0] * ( *projection )[8];
            ( *inverse )[13] = ( *inverse )[5] * ( *projection )[9];
        }
    }
}

inline std::array<float, 3> iris_unit_sun( std::array<float, 3> sun )
{
    const float length = std::hypot( sun[0], sun[1], sun[2] );
    if( !std::isfinite( length ) || length <= 0.f ) {
        return { 0.f, 1.f, 0.f };
    }
    for( float &axis : sun ) {
        axis /= length;
    }
    return sun;
}

inline fp3d_iris::uniform_values iris_scene_uniforms( const fp3d_iris::frame_inputs &frame,
        float near_plane, float far_plane )
{
    auto values = native_frame_uniform_values( frame );
    values.emplace( "fogEnd", std::vector<float>{
        frame.fog_distance > frame.fog_start ? frame.fog_distance : far_plane
    } );
    auto current = iris_camera_uniforms( frame.current.clip_from_scene, near_plane, far_plane );
    const auto prior = frame.previous ?
                       iris_camera_uniforms( frame.previous->clip_from_scene, near_plane, far_plane ) : current;
    if( !prior.empty() ) {
        values.emplace( "gbufferPreviousModelView", prior.at( "gbufferModelView" ) );
        values.emplace( "gbufferPreviousProjection", prior.at( "gbufferProjection" ) );
    }
    if( !current.empty() ) {
        const auto &view = std::get<std::vector<float>>( current.at( "gbufferModelView" ) );
        const auto sun = iris_unit_sun( frame.sun_direction );
        std::vector<float> sun_position( 3 ), moon_position( 3 );
        for( size_t axis = 0; axis < 3; ++axis ) {
            // Directions use the rotational portion of the column-packed matrix.
            sun_position[axis] = 100.f * ( view[axis] * sun[0] + view[axis + 4] * sun[1] +
                                           view[axis + 8] * sun[2] );
            moon_position[axis] = -sun_position[axis];
        }
        values.emplace( "shadowLightPosition", sun[1] < 0.f ? moon_position : sun_position );
        values.emplace( "upPosition", std::vector<float>{ 100.f * view[4], 100.f * view[5], 100.f * view[6] } );
        values.emplace( "sunPosition", std::move( sun_position ) );
        values.emplace( "moonPosition", std::move( moon_position ) );
    }
    values.merge( current );
    return values;
}

inline fp3d_iris::uniform_values iris_shadow_uniforms(
    const fp3d_gpu_camera_math::matrix4 &clip_from_world, const fp3d_camera::offset &eye )
{
    const auto &clip = clip_from_world.elements;
    const std::array<float, 3> scale{
        std::hypot( clip[0], clip[1], clip[2] ),
        std::hypot( clip[4], clip[5], clip[6] ),
        -2.f * std::hypot( clip[8], clip[9], clip[10] )
    };
    std::vector<float> view( 16 ), inverse_view( 16 ), projection( 16 ), inverse_projection( 16 );
    view[15] = inverse_view[15] = projection[15] = inverse_projection[15] = 1.f;
    for( size_t axis = 0; axis < 3; ++axis ) {
        if( scale[axis] == 0.f ) {
            return {};
        }
        for( size_t i = 0; i < 3; ++i ) {
            const float rotation = ( axis == 2 ? 2.f : 1.f ) * clip[axis * 4 + i] / scale[axis];
            view[i * 4 + axis] = inverse_view[axis * 4 + i] = rotation;
        }
        const auto index = axis * 4;
        const float translation = clip[index + 3] + clip[index] * eye.x +
                                  clip[index + 1] * eye.height + clip[index + 2] * eye.y;
        const float ndc_scale = axis == 1 ? -scale[axis] : scale[axis];
        projection[axis * 5] = ndc_scale;
        inverse_projection[axis * 5] = 1.f / ndc_scale;
        projection[12 + axis] = axis == 2 ? 2.f * translation - 1.f :
                                axis == 1 ? -translation : translation;
        inverse_projection[12 + axis] = -projection[12 + axis] / ndc_scale;
    }
    return {
        { "shadowModelView", std::move( view ) },
        { "shadowModelViewInverse", std::move( inverse_view ) },
        { "shadowProjection", std::move( projection ) },
        { "shadowProjectionInverse", std::move( inverse_projection ) }
    };
}


enum class iris_route_lane : unsigned char { opaque, shadow, translucent_shadow, shadow_only };

// Cache batch indices, never GPU handles, camera constants or draw counts.
// A new viewport can change the indices, so compare exactly the routing bits
// in order before using them again. Opaque, shadow and translucent ranges
// invalidate independently, including when a roof moves to the shadow-only list.
class iris_draw_route_cache
{
        struct pass {
            std::string name;
            std::vector<Uint32> indices;
            size_t base = 0;
            // Relative to the lane, even across frames that skip this pass.
            std::optional<size_t> rebuild_from;
        };
        struct lane {
            size_t first = 0;
            std::vector<Uint32> keys;
            std::vector<pass> passes;

            template<typename Key>
            void update( const std::vector<batch> &draws, size_t start, size_t end, const Key &key ) {
                // Dynamic actors often change only the tail after a stable
                // terrain prefix. Preserve exact routing decisions up to the
                // first difference, even when a pass skips several frames.
                // The translucent lane moves when earlier opaque or badge
                // counts change. Its routing keys are independent of that base.
                first = start;
                size_t keep = 0;
                const size_t common = std::min( keys.size(), end - start );
                while( keep < common && keys[keep] == key( draws[start + keep] ) ) {
                    ++keep;
                }
                if( keep == keys.size() && keep == end - start ) {
                    return;
                }
                keys.resize( end - start );
                std::transform( draws.begin() + start + keep, draws.begin() + end, keys.begin() + keep, key );
                for( auto &entry : passes ) {
                    if( !entry.rebuild_from || keep < *entry.rebuild_from ) {
                        entry.rebuild_from = keep;
                    }
                }
            }
        };

        static Uint32 key( const batch &draw, bool shadow ) {
            Uint32 bits = static_cast<Uint32>( draw.shore );
            bits = bits * 8 + static_cast<Uint32>( draw.shadow_caster );
            bits = bits * 2 + draw.horizons;
            bits = bits * 2 + draw.iris_terrain_material.has_value();
            bits = bits * 2 + draw.iris_model_id.has_value();
            bits = bits * 2 + draw.iris_terrain_solid;
            if( shadow ) {
                bits = bits * 2 + draw.iris_player_shadow;
                bits = bits * 2 + draw.distant_foliage;
                bits = bits * 2 + draw.iris_distant_flat_surface;
                bits = bits * 2 + draw.iris_ground_decal;
                bits = bits * 2 + draw.clear_glass;
                bits = bits * 2 + draw.iris_glass_material.has_value();
                bits = bits * 2 + draw.iris_water;
            } else {
                bits = bits * 2 + draw.iris_basic;
            }
            return bits;
        }

    public:
        void begin( const prepared_world &world, std::uint64_t revision ) {
            if( revision_ != revision ) {
                for( auto &section : lanes_ ) {
                    section.passes.clear();
                }
                revision_ = revision;
            }
            if( horizons_shadows_ != world.horizons_shadows ) {
                for( size_t i = 1; i < lanes_.size(); ++i ) {
                    lanes_[i].passes.clear();
                }
                horizons_shadows_ = world.horizons_shadows;
            }
            const auto camera_key = []( const batch &draw ) { return key( draw, false ); };
            const auto shadow_key = []( const batch &draw ) { return key( draw, true ); };
            lanes_[0].update( world.batches, 0, world.opaque_batches, camera_key );
            lanes_[1].update( world.batches, 0, world.opaque_batches, shadow_key );
            lanes_[2].update( world.batches, world.badge_end, world.blend_end, shadow_key );
            lanes_[3].update( world.shadow_only_batches, 0, world.shadow_only_batches.size(), shadow_key );
        }

        template<typename Accept>
        const std::vector<Uint32> &select( iris_route_lane domain, std::string_view name,
                                           const Accept &accept ) {
            auto &section = lanes_[static_cast<size_t>( domain )];
            const auto found = std::find_if( section.passes.begin(), section.passes.end(),
            [&]( const pass &entry ) { return entry.name == name; } );
            const bool fresh = found == section.passes.end();
            auto &entry = fresh ? section.passes.emplace_back() : *found;
            if( fresh ) {
                entry.name = name;
                entry.rebuild_from = 0;
            }
            if( entry.rebuild_from ) {
                const auto first_dirty = entry.base + *entry.rebuild_from;
                entry.indices.erase( std::lower_bound( entry.indices.begin(), entry.indices.end(), first_dirty ),
                                     entry.indices.end() );
            }
            // Only rebase retained indices, and only when the pass is used.
            if( entry.base != section.first ) {
                for( Uint32 &index : entry.indices ) {
                    index = static_cast<Uint32>( section.first + ( index - entry.base ) );
                }
                entry.base = section.first;
            }
            if( !entry.rebuild_from ) {
                ++hits;
                return entry.indices;
            }
            ++misses;
            const size_t from = section.first + *entry.rebuild_from;
            entry.rebuild_from.reset();
            const auto end = section.first + section.keys.size();
            for( size_t i = from; i < end; ++i ) {
                if( accept( i ) ) {
                    entry.indices.push_back( static_cast<Uint32>( i ) );
                }
            }
            return entry.indices;
        }

        unsigned hits = 0;
        unsigned misses = 0;

    private:
        std::array<lane, 4> lanes_;
        std::uint64_t revision_ = 0;
        bool horizons_shadows_ = false;
};

inline water_draw_binding bind_iris_shadow_draws( const prepared_world &world,
        const world_meshes &meshes, const fp3d_iris::shader_layout &vertex,
        fp3d_iris::uniform_values frame, fp3d_iris::graphics_stage &stage,
        const fp3d_iris::scene_post &post, std::string_view name, int water_material,
        iris_draw_route_cache *routes = nullptr )
{
    using uniform_key = std::tuple<bool, iris_caster, int, int, bool, bool, float>;
    const bool uses_wind = vertex.uniforms.count( "cata_iris_plant_exposure" );
    std::optional<uniform_key> previous;
    const auto append = [&]( const batch &draw, iris_caster caster,
                             Uint32 indirect_index = SDL_MAX_UINT32 ) -> water_draw_binding {
        const int terrain = draw.iris_glass_material.value_or( draw.iris_terrain_material.value_or( -1 ) );
        const int model = draw.iris_model_id.value_or( -1 );
        const bool plant_exposed = uses_wind && draw.iris_plant_exposed;
        const uniform_key key{ draw.resident, caster, terrain, model, draw.iris_terrain_solid, plant_exposed, draw.iris_plant_height };
        auto gpu_draw = meshes.indexed_draw_for( draw );
        gpu_draw.indirect_index = indirect_index;
        if( key == previous ) {
            stage.draws.push_back( gpu_draw );
            stage.draw_vertex_constants.repeat_last();
            return {};
        }
        const auto anchor = draw.resident ? meshes.resident_to_scene : std::array<float, 3>{};
        frame["cata_iris_anchor"] = std::vector<float>( anchor.begin(), anchor.end() );
        frame["cata_iris_material"] = std::vector<float>{
            static_cast<float>( terrain )
        };
        const std::int32_t render_stage = caster == iris_caster::water ? 15 :
                                          caster == iris_caster::glass ? 17 :
                                          caster == iris_caster::terrain ? ( draw.iris_terrain_solid ? 8 : 10 ) :
                                          caster == iris_caster::entity ? 11 :
                                          caster == iris_caster::block ? 12 : 0;
        frame["renderStage"] = std::vector<std::int32_t>{ render_stage };
        if( vertex.uniforms.count( "cata_iris_render_type" ) ) {
            frame["cata_iris_render_type"] = std::vector<float>{
                ( caster == iris_caster::water || caster == iris_caster::glass ) ? 1.f : -1.f
            };
        }
        frame["entityId"] = std::vector<std::int32_t>{
            caster == iris_caster::entity ? model : -1
        };
        frame["blockEntityId"] = std::vector<std::int32_t>{
            caster == iris_caster::block ? model : -1
        };
        frame["cata_iris_lightmap"] = std::vector<float>{ 0.f, plant_exposed ? 240.f : 0.f };
        if( uses_wind ) {
            frame["cata_iris_plant_exposure"] = std::vector<float>{ plant_exposed ? 1.f : 0.f };
            frame["cata_iris_plant_height"] = std::vector<float>{ draw.iris_plant_height };
        }
        auto packed = fp3d_iris::pack_frame_uniforms( vertex, frame );
        if( !packed.error.empty() || !packed.missing.empty() ) {
            return { std::move( packed.missing ), std::move( packed.error ) };
        }
        stage.draws.push_back( gpu_draw );
        stage.draw_vertex_constants.append( std::move( packed.bytes ) );
        previous = key;
        return {};
    };
    const bool translucent = post.shadow_is_translucent( name );
    const size_t first = translucent ? world.badge_end : 0;
    const size_t end = translucent ? world.blend_end : world.opaque_batches;
    const auto resolve_caster = []( const batch &draw ) {
        return draw.iris_glass_material ? iris_caster::glass :
               draw.iris_terrain_material && !draw.iris_model_id ? iris_caster::terrain : draw.shadow_caster;
    };
    const auto ordinary_shadow = [&]( size_t i ) {
        const auto &draw = world.batches[i];
        if( !iris_world_shadow_casts( post.properties().shadow_draws, draw.shadow_caster,
                                     draw.iris_player_shadow ) ||
            ( draw.horizons && !world.horizons_shadows ) ||
            draw.distant_foliage || draw.iris_distant_flat_surface || draw.iris_ground_decal ||
            ( draw.clear_glass && !draw.iris_glass_material ) ) {
            return false;
        }
        if( draw.horizons && post.uses_dh() &&
            ( !post.properties().dh_shadows || post.fragment_layout( "dh_shadow" ) ) ) {
            return false;
        }
        using geometry = model_key::shore_geometry;
        return !draw.iris_water && draw.shore != geometry::native_fill && draw.shore != geometry::iris_bed &&
               shore_geometry_visible( draw.shore, post.uses_water() ) &&
               post.shadow_program( translucent, resolve_caster( draw ), draw.iris_terrain_solid ) == name;
    };
    const auto *indices = routes ? &routes->select( translucent ? iris_route_lane::translucent_shadow :
                          iris_route_lane::shadow, name, ordinary_shadow ) : nullptr;
    const size_t count = indices ? indices->size() : end - first;
    for( size_t n = 0; n < count; ++n ) {
        const size_t i = indices ? ( *indices )[n] : first + n;
        if( !indices && !ordinary_shadow( i ) ) {
            continue;
        }
        const auto &draw = world.batches[i];
        auto result = append( draw, resolve_caster( draw ), static_cast<Uint32>( i ) );
        if( !result.error.empty() || !result.missing.empty() ) {
            return result;
        }
    }
    if( translucent && post.shadow_program( true, iris_caster::water ) == name ) {
        for( const auto &entry : world.reflective_batches ) {
            if( !entry.draws.iris_distant_flat_surface &&
                ( !entry.draws.horizons || world.horizons_shadows ) &&
                is_water( entry.surface ) && ( entry.iris_water_material || water_material != -1 ) ) {
                auto water = entry.draws;
                water.iris_terrain_material = entry.iris_water_material.value_or( water_material );
                auto result = append( water, iris_caster::water );
                if( !result.error.empty() || !result.missing.empty() ) {
                    return result;
                }
            }
        }
    }
    if( !translucent ) {
        const auto caster_for = []( const batch &draw ) {
            return draw.iris_terrain_material ? iris_caster::terrain : draw.shadow_caster;
        };
        const auto casts_only = [&]( size_t i ) {
            const auto &draw = world.shadow_only_batches[i];
            return iris_world_shadow_casts( post.properties().shadow_draws, draw.shadow_caster,
                                            draw.iris_player_shadow ) &&
                   post.shadow_program( false, caster_for( draw ), draw.iris_terrain_solid ) == name;
        };
        const auto *casters = routes ? &routes->select( iris_route_lane::shadow_only, name, casts_only ) :
                              nullptr;
        const size_t casters_count = casters ? casters->size() : world.shadow_only_batches.size();
        for( size_t n = 0; n < casters_count; ++n ) {
            const size_t i = casters ? ( *casters )[n] : n;
            if( !casters && !casts_only( i ) ) {
                continue;
            }
            const auto &draw = world.shadow_only_batches[i];
            auto result = append( draw, caster_for( draw ) );
            if( !result.error.empty() || !result.missing.empty() ) {
                return result;
            }
        }
    }
    return {};
}

inline water_draw_binding bind_iris_water_draws( const prepared_world &world,
        const world_meshes &meshes, const fp3d_iris::shader_layout &vertex,
        const fp3d_iris::material_id_map &materials, fp3d_iris::uniform_values frame,
        const std::array<float, 2> &lightmap, fp3d_iris::graphics_stage &stage, bool glass = false,
        bool skip_horizons = false )
{
    auto geometry = collect_water_geometry( world, meshes, skip_horizons );
    if( glass && world.has_iris_glass ) {
        for( Uint32 i = world.badge_end; i < world.blend_end; ++i ) {
            const auto &draw = world.batches[i];
            if( draw.iris_glass_material && !draw.clear_glass ) {
                const auto light = draw.iris_glass_light ?
                                   std::optional<std::uint32_t>( *draw.iris_glass_light * 0x01010101u ) : std::nullopt;
                geometry.push_back( { meshes.indexed_draw_for( draw ), {}, reflective_surface::none,
                                      light, draw.iris_glass_material } );
            }
        }
    }
    if( geometry.empty() ) {
        stage.draws.clear();
        stage.draw_vertex_constants.clear();
        return {};
    }
    if( !vertex.error.empty() || vertex.stage != "vert" ||
        !vertex.uniforms.count( "cata_iris_anchor" ) ||
        ( !vertex.uniforms.count( "cata_iris_water_lights" ) && !vertex.uniforms.count( "cata_iris_lightmap" ) ) ||
        !vertex.uniforms.count( "cata_iris_material" ) ) {
        return { {}, "Missing Iris native water vertex layout" };
    }
    fp3d_iris::virtual_material semantic_water;
    semantic_water.shader_id = "minecraft:water";
    semantic_water.surface = fp3d_iris::material_surface::water;
    const auto material = materials.resolve( semantic_water );
    if( !glass && !materials.has_selector( semantic_water.shader_id ) ) {
        return { {}, "Iris shader pack does not map minecraft:water" };
    }
    std::vector<fp3d_gpu::indexed_draw> draws;
    fp3d_iris::draw_uniforms constants;
    draws.reserve( geometry.size() );
    water_draw_binding result;
    const auto light_level = []( float value ) {
        return static_cast<std::uint32_t>( std::round( std::clamp( value / 16.f, 0.f, 15.f ) ) );
    };
    const auto fallback = light_level( lightmap[0] ) | ( light_level( lightmap[1] ) << 4 );
    // Local to this pass. Wind, time, camera and other frame inputs cannot
    // leak into a later invocation. Glass derives its lightmap differently.
    std::optional<std::tuple<int, std::uint32_t, bool, std::array<float, 3>>> previous;
    for( const auto &batch : geometry ) {
        const auto material_id = batch.iris_water_material ? batch.iris_water_material : material;
        if( !material_id ) {
            continue;
        }
        const auto lights = batch.iris_light.value_or( fallback * 0x01010101u );
        const bool water = is_water( batch.surface );
        const auto key = std::make_tuple( *material_id, lights, water, batch.anchor_to_scene );
        if( previous && *previous == key ) {
            constants.repeat_last();
        } else {
            previous = key;
            frame["cata_iris_material"] = std::vector<float>{
                static_cast<float>( *material_id )
            };
            frame["cata_iris_water_lights"] = std::vector<std::uint32_t>{ lights };
            frame["cata_iris_lightmap"] = water ?
                                          std::vector<float>( lightmap.begin(), lightmap.end() ) :
                                          std::vector<float>{ 16.f * ( lights & 15u ), 16.f * ( ( lights >> 4 ) & 15u ) };
            frame["cata_iris_anchor"] = std::vector<float>( batch.anchor_to_scene.begin(), batch.anchor_to_scene.end() );
            auto packed = fp3d_iris::pack_frame_uniforms( vertex, frame );
            if( !packed.error.empty() ) {
                return { {}, std::move( packed.error ) };
            }
            result.missing = std::move( packed.missing );
            constants.append( std::move( packed.bytes ) );
        }
        draws.push_back( batch.draw );
        if( water ) {
            result.water_instances += batch.draw.instance_count;
        }
    }
    stage.draws = std::move( draws );
    stage.draw_vertex_constants = std::move( constants );
    return result;
}

inline water_draw_binding bind_iris_dh_draws( const prepared_world &world,
        const world_meshes &meshes, const fp3d_iris::shader_layout &vertex,
        const fp3d_iris::shader_layout *fragment, fp3d_iris::uniform_values frame,
        fp3d_iris::graphics_stage &stage, bool water, bool shadow = false )
{
    if( shadow && !world.horizons_shadows ) {
        return {};
    }
    using C = fp3d_iris::material_class;
    // Shader packs use far for the distance covered by ordinary terrain.
    // Depth reconstruction continues to use the actual projection matrices.
    frame["far"] = std::vector<float>{ static_cast<float>( fp3d_snapshot::radius ) };
    const batch *previous = nullptr;
    bool has_fragment_constants = false;
    for( const auto &draw : world.batches ) {
        if( !draw.horizons || draw.shore == model_key::shore_geometry::native_fill ||
            ( draw.material_class == C::water ) != water ||
            ( shadow && ( draw.distant_foliage || draw.iris_distant_flat_surface ) ) ) {
            continue;
        }
        // The anchor depends only on residency and the lightmap only on
        // DH material. Keep every instance and its original draw order.
        if( previous && previous->resident == draw.resident && previous->dh_material == draw.dh_material ) {
            stage.draws.push_back( meshes.indexed_draw_for( draw ) );
            stage.draw_vertex_constants.repeat_last();
            if( has_fragment_constants ) {
                stage.draw_fragment_constants.repeat_last();
            }
            continue;
        }
        previous = &draw;
        const auto anchor = draw.resident ? meshes.resident_to_scene : std::array<float, 3>{};
        frame["cata_iris_anchor"] = std::vector<float>( anchor.begin(), anchor.end() );
        frame["cata_iris_material"] = std::vector<float>{ static_cast<float>( draw.dh_material ) };
        frame["cata_iris_lightmap"] = std::vector<float>{ draw.dh_material == 15 ? 240.f : 0.f, 240.f };
        auto vs = fp3d_iris::pack_frame_uniforms( vertex, frame );
        if( !vs.error.empty() || !vs.missing.empty() ) {
            return { std::move( vs.missing ), std::move( vs.error ) };
        }
        stage.draws.push_back( meshes.indexed_draw_for( draw ) );
        stage.draw_vertex_constants.append( std::move( vs.bytes ) );
        if( fragment ) {
            auto fs = fp3d_iris::pack_frame_uniforms( *fragment, frame );
            if( !fs.error.empty() || !fs.missing.empty() ) {
                return { std::move( fs.missing ), std::move( fs.error ) };
            }
            has_fragment_constants = !fs.bytes.empty();
            if( has_fragment_constants ) {
                stage.draw_fragment_constants.append( std::move( fs.bytes ) );
            }
        }
    }
    return {};
}

inline std::string_view iris_opaque_program( const batch &draw, const fp3d_iris::scene_post &post )
{
    if( draw.horizons && post.uses_dh() ) {
        return "dh_terrain";
    }
    if( draw.iris_model_id ) {
        const auto program = post.model_program( draw.shadow_caster );
        if( !program.empty() ) {
            return program;
        }
    }
    if( draw.iris_basic && post.uses_basic() ) {
        return "gbuffers_basic";
    }
    return draw.iris_terrain_material ? post.terrain_program( draw.iris_terrain_solid ) : std::string_view{};
}

inline fp3d_iris::material_class classify_iris_material( const batch &draw, bool opaque )
{
    using C = fp3d_iris::material_class;
    if( draw.material_class ) { return *draw.material_class; }
    if( draw.iris_water ) { return C::water; }
    if( draw.iris_glass_material ) { return C::glass; }
    if( draw.iris_weather ) { return C::weather; }
    if( !opaque ) { return C::translucent; }
    return draw.iris_terrain_material && !draw.iris_terrain_solid ? C::cutout : C::opaque;
}

inline fp3d_iris::material_route resolve_iris_route( const batch &draw, bool opaque,
        const fp3d_iris::scene_post *post, bool water, bool weather, bool glass )
{
    return fp3d_iris::route_material( classify_iris_material( draw, opaque ), {
        opaque && post && !iris_opaque_program( draw, *post ).empty(),
        ( water && draw.iris_water ) || ( glass && draw.iris_glass_material && !draw.clear_glass ),
        weather && draw.iris_weather
    } );
}

// GPU entities include ordinary actor and item cards as well as vehicle parts.
// Select their moving receiver independently of the VRM-only player draw.
// Both caster and vehicle_surface participate in the uniform cache key.
inline void set_model_receiver( fp3d_iris::uniform_values &frame, iris_caster caster,
                                bool vehicle_surface, bool uses_actor, bool uses_vehicle )
{
    if( uses_actor ) {
        const bool actor = caster == iris_caster::entity && !vehicle_surface;
        frame["cata_iris_avatar"] = std::vector<std::int32_t>{ actor ? 1 : 0 };
    }
    if( uses_vehicle ) {
        frame["cata_iris_vehicle"] = std::vector<std::int32_t>{ vehicle_surface ? 1 : 0 };
    }
}

inline water_draw_binding bind_iris_opaque_draws( const prepared_world &world,
        const world_meshes &meshes, const fp3d_iris::shader_layout &vertex,
        const fp3d_iris::shader_layout &fragment, fp3d_iris::uniform_values frame,
        fp3d_iris::graphics_stage &stage, const std::array<SDL_GPUBuffer *, 2> &lights, const fp3d_iris::scene_post &post,
        std::string_view name, iris_draw_route_cache *routes = nullptr )
{
    const bool model = fp3d_shaderpacks::is_iris_model_program( name );
    const auto frame_alpha = frame.extract( "alphaTestRef" );
    const bool uses_alpha_test = model && fragment.uniforms.count( "alphaTestRef" );
    const bool uses_actor = model && fragment.uniforms.count( "cata_iris_avatar" );
    const bool uses_vehicle = model && fragment.uniforms.count( "cata_iris_vehicle" );
    const bool uses_wind = vertex.uniforms.count( "cata_iris_plant_exposure" );
    using uniform_key = std::tuple<bool, int, iris_caster, int, std::optional<float>, bool, float, Uint32, bool>;
    std::optional<uniform_key> previous;
    const auto accepts = [&]( size_t index ) {
        const auto &draw = world.batches[index];
        return shore_geometry_visible( draw.shore, post.uses_water() ) &&
               iris_opaque_program( draw, post ) == name;
    };
    const auto *indices = routes ? &routes->select( iris_route_lane::opaque, name, accepts ) : nullptr;
    const size_t count = indices ? indices->size() : world.opaque_batches;
    for( size_t n = 0; n < count; ++n ) {
        const size_t index = indices ? ( *indices )[n] : n;
        if( !indices && !accepts( index ) ) {
            continue;
        }
        const auto &draw = world.batches[index];
        if( !lights[draw.resident] ) {
            return { {}, "Missing Iris opaque geometry instance light buffer" };
        }
        auto gpu_draw = meshes.indexed_draw_for( draw );
        gpu_draw.instance_light = lights[draw.resident];
        gpu_draw.indirect_index = static_cast<Uint32>( index );
        const int material = model ? draw.iris_model_id.value_or( -1 ) : *draw.iris_terrain_material;
        std::optional<float> alpha;
        bool vehicle_surface = false;
        if( ( uses_alpha_test || uses_vehicle ) && !draw.resident && !world.iris_vehicle_instances.empty() ) {
            const auto vehicle = world.iris_vehicle_instances.find( draw.first_instance );
            if( vehicle != world.iris_vehicle_instances.end() ) {
                vehicle_surface = uses_vehicle;
                if( uses_alpha_test ) {
                    alpha = vehicle->second.alpha_cutoff;
                }
            }
        }
        const bool plant_exposed = uses_wind && draw.iris_plant_exposed;
        const Uint32 surface_mode = iris_surface_draw_mode( draw );
        const uniform_key key{ draw.resident, material, model ? draw.shadow_caster : iris_caster::unclassified,
                               model ? draw.iris_item_id : -1, alpha, plant_exposed, draw.iris_plant_height,
                               surface_mode, vehicle_surface };
        if( key == previous ) {
            stage.draws.push_back( gpu_draw );
            stage.draw_vertex_constants.repeat_last();
            if( !stage.draw_fragment_constants.empty() ) {
                stage.draw_fragment_constants.repeat_last();
            }
            continue;
        }
        const auto anchor = draw.resident ? meshes.resident_to_scene : std::array<float, 3>{};
        frame["cata_iris_material"] = std::vector<float>{ static_cast<float>( material ) };
        frame["cata_iris_surface_mode"] = std::vector<Uint32>{ surface_mode };
        if( uses_wind ) {
            frame["cata_iris_plant_exposure"] = std::vector<float>{ plant_exposed ? 1.f : 0.f };
            frame["cata_iris_plant_height"] = std::vector<float>{ draw.iris_plant_height };
        }
        if( model ) {
            set_model_receiver( frame, draw.shadow_caster, vehicle_surface, uses_actor, uses_vehicle );
            if( name == "gbuffers_basic" ) {
                frame["renderStage"] = std::vector<std::int32_t>{ 0 };
            }
            frame["entityId"] = std::vector<std::int32_t>{ draw.shadow_caster == iris_caster::entity ? material : -1 };
            frame["blockEntityId"] = std::vector<std::int32_t>{ draw.shadow_caster == iris_caster::block ? material : -1 };
            frame["currentRenderedItemId"] = std::vector<std::int32_t>{ draw.iris_item_id };
            frame["entityColor"] = std::vector<float>{ 0.f, 0.f, 0.f, 0.f };
            if( alpha ) {
                frame["alphaTestRef"] = std::vector<float>{ *alpha };
            } else if( frame_alpha ) {
                frame["alphaTestRef"] = frame_alpha.mapped();
            } else {
                frame.erase( "alphaTestRef" );
            }
        }
        frame["cata_iris_anchor"] = std::vector<float>( anchor.begin(), anchor.end() );
        auto packed = fp3d_iris::pack_frame_uniforms( vertex, frame );
        if( !packed.error.empty() || !packed.missing.empty() ) {
            return { std::move( packed.missing ), std::move( packed.error ) };
        }
        stage.draws.push_back( gpu_draw );
        stage.draw_vertex_constants.append( std::move( packed.bytes ) );
        if( model ) {
            auto constants = fp3d_iris::pack_frame_uniforms( fragment, frame );
            if( !constants.error.empty() || !constants.missing.empty() ) {
                return { std::move( constants.missing ), std::move( constants.error ) };
            }
            if( !constants.bytes.empty() ) {
                stage.draw_fragment_constants.append( std::move( constants.bytes ) );
            }
        }
        previous = key;
    }
    return {};
}

inline water_draw_binding append_iris_player( const std::vector<fp3d_player_model::iris_draw> &draws,
        const fp3d_iris::shader_layout &vertex, const fp3d_iris::shader_layout *fragment,
        fp3d_iris::uniform_values frame, fp3d_iris::graphics_stage &stage, int material, bool shadow,
        bool translucent = false, bool hand = false )
{
    frame["cata_iris_anchor"] = std::vector<float>{ 0.f, 0.f, 0.f };
    frame["cata_iris_material"] = std::vector<float>{ static_cast<float>( material ) };
    frame["cata_iris_plant_exposure"] = std::vector<float>{ 0.f };
    frame["cata_iris_render_type"] = std::vector<float>{ -1.f };
    frame["cata_iris_surface_mode"] = std::vector<Uint32>{ 0u };
    if( !hand ) {
        frame["cata_iris_lightmap"] = std::vector<float>{ 0.f, 0.f };
        frame["renderStage"] = std::vector<std::int32_t>{ shadow || translucent ? 11 : 0 };
        frame["currentRenderedItemId"] = std::vector<std::int32_t>{ -1 };
    }
    frame["entityId"] = std::vector<std::int32_t>{ material };
    frame["cata_iris_avatar"] = std::vector<std::int32_t>{ shadow ? 0 : 1 };
    if( !draws.empty() ) {
        frame["cata_iris_anchor"] = std::vector<float>( draws.front().anchor.begin(),
                                     draws.front().anchor.end() );
    }
    frame["blockEntityId"] = std::vector<std::int32_t>{ -1 };
    frame["entityColor"] = std::vector<float>{ 0.f, 0.f, 0.f, 0.f };
    std::vector<std::pair<Uint32, SDL_GPUTextureSamplerBinding fp3d_player_model::iris_draw::*>> material_slots;
    if( fragment ) {
        for( Uint32 i = 0; i < fragment->samplers.size(); ++i ) {
            const auto &sampler = fragment->samplers[i];
            if( sampler.readonly_texture ) {
                continue;
            }
            if( sampler.name == "tex" || sampler.name == "gtexture" ||
                sampler.name == "cata_iris_legacy_texture" ||
                sampler.name == "cata_iris_coverage_atlas" ) {
                material_slots.emplace_back( i, &fp3d_player_model::iris_draw::albedo );
            } else if( sampler.name == "normals" ) {
                material_slots.emplace_back( i, &fp3d_player_model::iris_draw::normal );
            } else if( sampler.name == "specular" ) {
                material_slots.emplace_back( i, &fp3d_player_model::iris_draw::specular );
            }
        }
    }
    std::optional<float> previous_cutoff;
    const bool toon_shader = !shadow && fragment && fragment->uniforms.count( "cata_iris_toon" );
    const fp3d_player_model::iris_toon *previous_toon = nullptr;
    bool fragment_constants = false;
    for( const auto &draw : draws ) {
        const bool same_cutoff = previous_cutoff == draw.cutoff;
        if( same_cutoff ) {
            stage.draw_vertex_constants.repeat_last();
        } else {
            frame["alphaTestRef"] = std::vector<float>{ draw.cutoff };
            auto vs = fp3d_iris::pack_frame_uniforms( vertex, frame );
            if( !vs.error.empty() || !vs.missing.empty() ) {
                return { std::move( vs.missing ), std::move( vs.error ) };
            }
            stage.draw_vertex_constants.append( std::move( vs.bytes ) );
        }
        if( fragment ) {
            const auto &toon = draw.toon;
            const bool same_material = !toon_shader || ( previous_toon &&
                                       previous_toon->params == toon.params &&
                                       previous_toon->shade_shift == toon.shade_shift &&
                                       previous_toon->rim_power == toon.rim_power );
            if( same_cutoff && same_material ) {
                if( fragment_constants ) {
                    stage.draw_fragment_constants.repeat_last();
                }
            } else {
                if( toon_shader ) {
                    frame["cata_iris_toon"] = std::vector<float>( toon.params.begin(), toon.params.end() );
                    frame["cata_iris_toon_shade"] = std::vector<float>( toon.shade_shift.begin(), toon.shade_shift.end() );
                    frame["cata_iris_toon_rim"] = std::vector<float>( toon.rim_power.begin(), toon.rim_power.end() );
                    previous_toon = &toon;
                }
                auto fs = fp3d_iris::pack_frame_uniforms( *fragment, frame );
                if( !fs.error.empty() || !fs.missing.empty() ) {
                    return { std::move( fs.missing ), std::move( fs.error ) };
                }
                fragment_constants = !fs.bytes.empty();
                if( fragment_constants ) {
                    stage.draw_fragment_constants.append( std::move( fs.bytes ) );
                }
            }
        }
        previous_cutoff = draw.cutoff;
        for( const auto &[slot, texture] : material_slots ) {
            stage.draw_textures[stage.draws.size()].emplace( slot, draw.*texture );
        }
        auto geometry = draw.geometry;
        if( shadow ) {
            geometry.instance_light = nullptr;
        }
        if( draw.distant_count > 0 && ( shadow || draw.distant_color ) ) {
            geometry.first_index = draw.distant_first_index;
            geometry.index_count = draw.distant_count;
        }
        stage.draws.push_back( geometry );
    }
    return {};
}

inline water_draw_binding bind_iris_weather_draws( const prepared_world &world,
        const world_meshes &meshes, const fp3d_iris::shader_layout &vertex,
        fp3d_iris::uniform_values values, fp3d_iris::graphics_stage &stage )
{
    for( Uint32 index = world.badge_end; index < world.blend_end; ++index ) {
        const auto &draw = world.batches[index];
        if( draw.iris_weather ) {
            stage.draws.push_back( meshes.indexed_draw_for( draw ) );
        }
    }
    if( stage.draws.empty() ) {
        return {};
    }
    values["cata_iris_anchor"] = std::vector<float>{ 0.f, 0.f, 0.f };
    values["cata_iris_lightmap"] = std::vector<float>{ 240.f, 240.f };
    values["cata_iris_material"] = std::vector<float>{ -1.f };
    auto packed = fp3d_iris::pack_frame_uniforms( vertex, values );
    if( !packed.bytes.empty() ) {
        stage.draw_vertex_constants.append( std::move( packed.bytes ) );
        stage.draw_vertex_constants.repeat_last( stage.draws.size() - 1 );
    }
    return { std::move( packed.missing ), std::move( packed.error ) };
}

inline void iris_hand_camera( fp3d_iris::uniform_values &frame,
                              const fp3d_player_model::hand_view &view,
                              std::optional<fp3d_player_model::avatar_hand> side = std::nullopt )
{
    // The held mesh has already been rotated into grip space. Only the
    // skinned arms need the additional rotation around each wrist.
    auto values = iris_camera_uniforms( side ? view.arm_projection( *side ) : view.projection, .02f, 5.f );
    // Match MC_HAND_DEPTH. Retain depth ordering within the grip and keep
    // the hand in front of nearby walls. Leave world lighting and time intact.
    auto &projection = std::get<std::vector<float>>( values.at( "gbufferProjection" ) );
    auto &inverse = std::get<std::vector<float>>( values.at( "gbufferProjectionInverse" ) );
    constexpr float hand_depth = .125f;
    projection[10] *= hand_depth;
    projection[14] *= hand_depth;
    inverse[11] /= hand_depth;
    for( auto &[key, value] : values ) {
        if( key != "near" && key != "far" ) {
            frame.insert_or_assign( key, std::move( value ) );
        }
    }
}

inline water_draw_binding bind_iris_hand_draw( const batch &draw, const world_meshes &meshes,
        const fp3d_iris::shader_layout &vertex, const fp3d_iris::shader_layout &fragment,
        fp3d_iris::uniform_values values, fp3d_iris::graphics_stage &stage,
        const std::array<int, 2> &light, int item_id, bool translucent,
        SDL_GPUBuffer *instance_light = nullptr )
{
    values["cata_iris_anchor"] = std::vector<float>{ 0.f, 0.f, 0.f };
    values["cata_iris_lightmap"] = std::vector<float>{ static_cast<float>( light[0] ),
                                  static_cast<float>( light[1] ) };
    values["cata_iris_material"] = std::vector<float>{ -1.f };
    values["cata_iris_surface_mode"] = std::vector<Uint32>{ 0u };
    values["cata_iris_avatar"] = std::vector<std::int32_t>{ 0 };
    // Iris WorldRenderingPhase.HAND_SOLID and HAND_TRANSLUCENT.
    values["renderStage"] = std::vector<std::int32_t>{ translucent ? 23 : 16 };
    values["entityId"] = std::vector<std::int32_t>{ -1 };
    values["blockEntityId"] = std::vector<std::int32_t>{ -1 };
    values["entityColor"] = std::vector<float>{ 0.f, 0.f, 0.f, 0.f };
    values["currentRenderedItemId"] = std::vector<std::int32_t>{ item_id };
    auto vs = fp3d_iris::pack_frame_uniforms( vertex, values );
    auto fs = fp3d_iris::pack_frame_uniforms( fragment, values );
    for( auto *packed : { &vs, &fs } ) {
        if( !packed->missing.empty() || !packed->error.empty() ) {
            return { std::move( packed->missing ), std::move( packed->error ) };
        }
    }
    stage.draws.push_back( meshes.indexed_draw_for( draw ) );
    stage.draws.back().instance_light = instance_light;
    stage.draw_vertex_constants.append( std::move( vs.bytes ) );
    if( !fs.bytes.empty() ) {
        stage.draw_fragment_constants.append( std::move( fs.bytes ) );
    }
    return {};
}

inline bool record_shadow( SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *depth_texture,
                           const fp3d_gpu_camera_math::matrix4 &clip_from_world,
                           const prepared_world &world, SDL_GPUTexture *atlas,
                           const fp3d_gpu::textured_pipeline &pipeline,
                           const world_meshes &meshes, SDL_GPUBuffer *instances,
                           SDL_GPUBuffer *commands, bool point_atlas, bool iris_water, bool sunlight,
                           fp3d_player_model::player_renderer *player,
                           const fp3d_iris::shadow_participants *policy = nullptr )
{
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = depth_texture;
    depth.clear_depth = 1;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_STORE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    auto *pass = SDL_BeginGPURenderPass( cmd, nullptr, 0, &depth );
    if( !pass ) {
        return false;
    }
    bool drawn = true;
    const size_t faces = point_atlas ? world.point_faces.size() : 1;
    for( size_t face = 0; face < faces && drawn; ++face ) {
        if( point_atlas ) {
            const float size = fp3d_gpu::point_shadow_face_size;
            const SDL_GPUViewport area{ ( face % 3 ) * size, ( face / 3 ) * size,
                                        size, size, 0.f, 1.f };
            SDL_SetGPUViewport( pass, &area );
        }
        const auto &matrix = point_atlas ? world.point_faces[face] : clip_from_world;
        drawn = pipeline.bind( cmd, pass, atlas, matrix, instances );
        const auto draw_range = [&]( size_t first, size_t count ) {
            return meshes.draw_indirect( cmd, pass, commands, world.batches, first, count, matrix );
        };
        const auto opaque_end = world.batches.begin() + world.opaque_batches;
        const auto casts_shadow = [&]( const batch &entry ) {
            using geometry = model_key::shore_geometry;
            return ( !policy || iris_world_shadow_casts( *policy, entry.shadow_caster, entry.iris_player_shadow ) ) &&
                   !entry.iris_ground_decal && !( sunlight && entry.distant_foliage ) &&
                   ( !entry.horizons || world.horizons_shadows ) &&
                   ( !world.has_iris_shore_geometry || entry.shore == geometry::native_fill ||
                     entry.shore == geometry::iris_bed || shore_geometry_visible( entry.shore, iris_water ) );
        };
        for( auto first = std::find_if( world.batches.begin(), opaque_end, casts_shadow );
             drawn && first != opaque_end; ) {
            const auto next = std::find_if_not( first, opaque_end, casts_shadow );
            drawn = draw_range( first - world.batches.begin(), next - first );
            first = std::find_if( next, opaque_end, casts_shadow );
        }
        for( const auto &structure : world.shadow_only_batches ) {
            if( !drawn ) {
                break;
            }
            if( casts_shadow( structure ) ) {
                meshes.vertex_constants( cmd, matrix, {}, structure.resident );
                drawn = meshes.draw( pass, structure );
            }
        }
        if( drawn && player && ( !policy || policy->player ) && world.vrm_player_position ) {
            drawn = player->draw_shadow( cmd, pass, matrix, *world.vrm_player_position );
        }
    }
    SDL_EndGPURenderPass( pass );
    return drawn;
}

// Draw the visibility floor after all pack exposure, darkness and tonemapping.
// Only actors already captured by native LOS participate; roofs retain depth.
inline bool record_actor_readability( SDL_GPUCommandBuffer *cmd, fp3d_gpu::scene_target &target,
        const prepared_world &world, SDL_GPUTexture *atlas, const scene_pipelines &pipelines,
        const world_meshes &meshes, SDL_GPUBuffer *instances )
{
    if( world.readable_actors.empty() ) {
        return true;
    }
    SDL_GPUColorTargetInfo color{};
    color.texture = target.native_color();
    color.load_op = SDL_GPU_LOADOP_LOAD;
    color.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = target.actor_depth();
    if( !depth.texture ) {
        return false;
    }
    depth.clear_depth = 1.f;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    auto *pass = SDL_BeginGPURenderPass( cmd, &color, 1, &depth );
    if( !pass ) {
        return false;
    }
    const auto bind = [&]( fp3d_gpu::mesh_pass state ) {
        return pipelines[static_cast<size_t>( state )].bind( cmd, pass, atlas, world.camera,
                instances, world.base_light );
    };
    const auto draw = [&]( const batch &entry ) {
        meshes.vertex_constants( cmd, world.camera, world.base_light, entry.resident );
        return meshes.draw( pass, entry );
    };
    bool drawn = bind( fp3d_gpu::mesh_pass::actor_roof_mask );
    for( const auto &entry : world.batches ) {
        if( drawn && entry.actor_roof_occluder ) {
            drawn = draw( entry );
        }
    }
    drawn = drawn && bind( fp3d_gpu::mesh_pass::blend );
    for( const auto &entry : world.readable_actors ) {
        if( drawn ) {
            drawn = draw( entry );
        }
    }
    drawn = drawn && bind( fp3d_gpu::mesh_pass::badges );
    for( const auto &entry : world.priority_actor_badges ) {
        if( drawn ) {
            drawn = draw( entry );
        }
    }
    SDL_EndGPURenderPass( pass );
    return drawn;
}

struct world_pass_targets {
    SDL_GPUTexture *color = nullptr;
    SDL_GPUTexture *depth = nullptr;
    SDL_GPUTexture *water_depth = nullptr;
    const fp3d_gpu::textured_pipeline *behind_water = nullptr;
    bool replace_weather = false;
    const fp3d_gpu::textured_pipeline *opaque_replay = nullptr;
    const fp3d_shaderpacks::iris_native_sky *iris_sky = nullptr;
    bool replace_glass = false;
    bool iris_geometry_overlay = false;
    bool iris_player_opaque = false;
    SDL_GPUTextureFormat color_format = fp3d_gpu::scene_target::color_format();
    bool replace_horizons = false;
    bool iris_player_blended = false;
    bool replay_player_opaque = false;
    bool linear_player_color = false;
};

inline fp3d_gpu::directional_light avatar_pass_light( const prepared_world &world,
        const world_pass_targets &pass )
{
    auto light = world.base_light;
    if( world.vrm_has_receiver_columns && ( pass.iris_geometry_overlay || pass.replay_player_opaque ) ) {
        // Fades, outlines and sorted alpha still use the native shader. Match
        // the body receiver, ignoring packed foot/head samples in higher bits.
        const float sky = ( ( world.vrm_player_light >> 4 ) & 15u ) / 15.f;
        const float lamp = ( world.vrm_player_light & 15u ) / 15.f;
        const float daylight = world.atmosphere.forward_and_daylight[3];
        light.direction_ambient[3] *= std::max( sky * daylight, lamp );
        light.direct_and_padding[0] = sky * world.atmosphere.sun_direction_strength[3];
    } else if( world.overhead ) {
        light.direction_ambient[3] = std::max( .35f, light.direction_ambient[3] );
    }
    return light;
}

// Composite after native/Iris scene lighting. The actor attachment keeps
// hands and props depth-tested together without touching world/FSR depth.
inline bool record_model_hands( SDL_GPUCommandBuffer *cmd, fp3d_gpu::scene_target &target,
                               const prepared_world &world, fp3d_player_model::player_renderer &player,
                               const world_meshes &meshes, SDL_GPUTexture *atlas,
                               const fp3d_gpu::textured_pipeline &pipeline )
{
    const auto &view = *world.model_hands;
    SDL_GPUColorTargetInfo color{};
    color.texture = target.native_color();
    color.load_op = SDL_GPU_LOADOP_LOAD;
    color.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = target.actor_depth();
    depth.clear_depth = 1.f;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
    auto *pass = depth.texture ? SDL_BeginGPURenderPass( cmd, &color, 1, &depth ) : nullptr;
    if( !pass ) {
        return false;
    }
    auto light = world.base_light;
    light.direction_ambient[3] = std::clamp( light.direction_ambient[3] + .19f, .40f, .66f );
    light.direct_and_padding[0] = std::clamp( light.direct_and_padding[0], .15f, .55f );
    bool ok = !world.view_item ||
              ( pipeline.bind( cmd, pass, atlas, view.projection, meshes.dynamic_instances, light ) &&
                meshes.draw( pass, *world.view_item ) );
    using fp3d_player_model::avatar_hand;
    // Character shaders work in linear colour. Keep the highlights on pale skin and cuffs.
    light.direction_ambient[3] *= .33f;
    light.direct_and_padding[0] *= .51f;
    for( bool transparent : { false, true } ) {
        for( const auto side : { avatar_hand::left, avatar_hand::right } ) {
            const auto &position = side == avatar_hand::left ? view.left : view.right;
            ok = ok && player.draw( cmd, pass, view.arm_projection( side ), light, {}, {}, position, transparent,
                                    {}, target.color_format(), false, 1.f, false, false, side );
        }
    }
    SDL_EndGPURenderPass( pass );
    return ok;
}

inline bool initialize_opaque_replay( SDL_GPUDevice *device, fp3d_gpu::textured_pipeline &pipeline,
                                      SDL_GPUTextureFormat format )
{
    if( pipeline.ready() ) {
        return true;
    }
    auto *vs = shader( device, fp3d_gpu_shader_bytes::base_vertex,
                       sizeof( fp3d_gpu_shader_bytes::base_vertex ), true, 1, 0 );
    auto *fs = shader( device, fp3d_gpu_shader_bytes::base_fragment,
                       sizeof( fp3d_gpu_shader_bytes::base_fragment ), false, 1, 6 );
    const bool initialized = pipeline.initialize( device, vs, fs, fp3d_gpu::mesh_pass::opaque_replay,
                             format );
    for( auto *stage : { vs, fs } ) {
        if( stage ) {
            SDL_ReleaseGPUShader( device, stage );
        }
    }
    return initialized;
}

inline bool initialize_behind_water( SDL_GPUDevice *device, fp3d_gpu::textured_pipeline &pipeline,
                                     SDL_GPUTextureFormat format = fp3d_gpu::scene_target::color_format() )
{
    if( pipeline.ready() ) {
        return true;
    }
    auto *vs = shader( device, fp3d_gpu_shader_bytes::base_vertex,
                       sizeof( fp3d_gpu_shader_bytes::base_vertex ), true, 1, 0 );
    auto *fs = shader( device, fp3d_gpu_shader_bytes::behind_water_fragment,
                       sizeof( fp3d_gpu_shader_bytes::behind_water_fragment ), false, 1, 7 );
    const bool initialized = pipeline.initialize( device, vs, fs, fp3d_gpu::mesh_pass::blend, format );
    for( auto *stage : { vs, fs } ) {
        if( stage ) {
            SDL_ReleaseGPUShader( device, stage );
        }
    }
    return initialized;
}

inline bool record_world( SDL_GPUCommandBuffer *cmd, fp3d_gpu::scene_target &target,
                          const prepared_world &world, SDL_GPUTexture *atlas,
                          const scene_pipelines &pipelines,
                          const world_meshes &meshes, SDL_GPUBuffer *instances,
                          SDL_GPUBuffer *commands, const fp3d_gpu::shadow_maps &maps = {},
                          const fp3d_gpu::sky_pipeline *sky = nullptr, bool retain_depth = false,
                          SDL_GPUTexture *pbr_atlas = nullptr,
                          const fp3d_gpu::textured_pipeline *background = nullptr,
                          const compute_draws *compute = nullptr,
                          fp3d_iris::borrowed_scene_images *iris_scene = nullptr,
                          bool opaque_only = false, world_pass_targets resume = {},
                          const fp3d_iris::scene_post *iris_terrain = nullptr,
                          fp3d_player_model::player_renderer *player = nullptr )
{
    if( iris_scene && !target.sampleable_depth() ) {
        return SDL_SetError( "Iris world input requires sampleable scene depth" );
    }
    auto atmosphere = world.atmosphere;
    if( !pbr_atlas ) {
        atmosphere.pbr_eye_strength[3] = 0;
    }
    if( !maps.beam ) {
        atmosphere.beam_index_and_texel[0] = 0;
    }
    if( !maps.point ) {
        atmosphere.point_index_and_texel[0] = 0;
    }
    if( !maps.sun ) {
        atmosphere.sun_direction_strength[3] = 0;
    } else if( !maps.far_sun ) {
        atmosphere.sun_clip_from_world = world.single_sun_clip_from_world;
        atmosphere.sun_texel_sizes[1] = 0;
    }
    SDL_GPUColorTargetInfo color{};
    color.texture = resume.color ? resume.color : target.native_color();
    color.clear_color = sky ? SDL_FColor{ 0, 0, 0, 1 } : SDL_FColor{ .04f, .05f, .06f, 1 };
    color.load_op = resume.color ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
    color.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = resume.depth ? resume.depth : target.depth();
    depth.clear_depth = 1;
    depth.load_op = resume.depth ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
    depth.store_op = retain_depth || iris_scene || resume.depth ?
                     SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    auto *pass = SDL_BeginGPURenderPass( cmd, &color, 1, &depth );
    if( !pass ) { return false; }
    const std::array<Uint32, 5> boundaries{ 0, world.opaque_batches, world.badge_end,
        world.blend_end, static_cast<Uint32>( world.batches.size() )
    };
    bool drawn = true;
    constexpr size_t blend_pass = static_cast<size_t>( fp3d_gpu::mesh_pass::blend );
    const size_t first_pass = resume.behind_water ? blend_pass :
                              ( resume.color && !resume.opaque_replay ? 1 : 0 );
    const size_t end_pass = resume.behind_water ? blend_pass + 1 : ( opaque_only ? 1 : static_cast<size_t>( fp3d_gpu::mesh_pass::actor_roof_mask ) );
    const bool draw_avatar = player && world.vrm_player_position && world.vrm_player_visible &&
                             !resume.behind_water && ( !resume.opaque_replay || resume.replay_player_opaque ) &&
                             player->camera_intersects( world.camera, *world.vrm_player_position );
    const auto avatar_light = avatar_pass_light( world, resume );
    for( size_t i = first_pass; i < end_pass && drawn; ++i ) {
        const Uint32 first = boundaries[i];
        const Uint32 count = boundaries[i + 1] - first;
        if( i == blend_pass && draw_avatar && resume.iris_geometry_overlay && resume.iris_player_opaque ) {
            drawn = player->draw( cmd, pass, world.camera, avatar_light, atmosphere, maps,
                                  *world.vrm_player_position, false, {}, resume.color_format, true,
                                  1.f, false, resume.linear_player_color );
            if( !drawn ) {
                break;
            }
        }
        const bool merge_avatar_blends = i == blend_pass && draw_avatar && !resume.iris_player_blended &&
                                         !world.sorted_blend_depths.empty();
        if( count ) {
            const bool opaque = i == static_cast<size_t>( fp3d_gpu::mesh_pass::opaque );
            const auto &pipeline = resume.opaque_replay ? *resume.opaque_replay :
                                   resume.behind_water ? *resume.behind_water : pipelines[i];
            bool pipeline_bound = false;
            const auto record_range = [&]( Uint32 begin, Uint32 end ) {
                // Some packs take every opaque batch. Leave both vertex
                // slots untouched if the native sky will be the first draw.
                if( !pipeline_bound ) {
                    pipeline_bound = pipeline.bind( cmd, pass, atlas, world.camera, instances,
                                                    world.base_light, atmosphere, maps, pbr_atlas,
                                                    resume.water_depth );
                    if( !pipeline_bound ) {
                        return false;
                    }
                } else {
                    meshes.vertex_constants( cmd, world.camera, world.base_light, false );
                }
                return compute && opaque ?
                       meshes.draw_opaque( cmd, pass, commands, world, *compute, begin, end ) :
                       meshes.draw_indirect( cmd, pass, commands, world.batches, begin, end - begin,
                                             world.camera, world.base_light );
            };
            const auto draw_range = [&]( Uint32 begin, Uint32 end ) {
                if( !resume.replace_horizons ) {
                    return record_range( begin, end );
                }
                while( begin < end ) {
                    if( world.batches[begin].horizons ) {
                        ++begin;
                        continue;
                    }
                    Uint32 next = begin + 1;
                    while( next < end && !world.batches[next].horizons ) {
                        ++next;
                    }
                    if( !record_range( begin, next ) ) {
                        return false;
                    }
                    begin = next;
                }
                return true;
            };
            if( merge_avatar_blends ) {
                const auto &depths = world.sorted_blend_depths;
                const Uint32 sorted_first = world.sorted_blend_begin;
                const Uint32 sorted_end = sorted_first + static_cast<Uint32>( depths.size() );
                Uint32 cursor = sorted_first;
                const auto draw_behind = [&]( float depth ) {
                    Uint32 end = cursor;
                    while( end < sorted_end && depths[end - sorted_first] >= depth ) {
                        ++end;
                    }
                    if( end == cursor ) {
                        return true;
                    }
                    pipeline_bound = false;
                    const bool ok = draw_range( cursor, end );
                    cursor = end;
                    return ok;
                };
                drawn = ( first == sorted_first || draw_range( first, sorted_first ) ) &&
                        player->draw( cmd, pass, world.camera, avatar_light, atmosphere, maps,
                                      *world.vrm_player_position, true, draw_behind, resume.color_format,
                                      false, world.vrm_player_opacity, false, resume.linear_player_color ) &&
                        draw_behind( -std::numeric_limits<float>::infinity() );
                if( drawn && sorted_end < boundaries[i + 1] ) {
                    pipeline_bound = false;
                    drawn = draw_range( sorted_end, boundaries[i + 1] );
                }
            } else if( ( opaque && ( iris_scene || iris_terrain || world.has_iris_shore_geometry ) ) ||
                ( i == blend_pass && ( resume.replace_weather || resume.replace_glass ) ) ) {
                const auto end = world.batches.begin() + boundaries[i + 1];
                auto begin = world.batches.begin() + first;
                const auto replaced = [&]( const batch &entry ) {
                    const auto route = resolve_iris_route( entry, opaque, iris_terrain,
                                       iris_scene != nullptr, resume.replace_weather, resume.replace_glass );
                    using R = fp3d_iris::material_route;
                    return route == R::pack_opaque || route == R::pack_water || route == R::pack_weather ||
                           !shore_geometry_visible( entry.shore, iris_scene != nullptr );
                };
                while( drawn && begin != end ) {
                    begin = std::find_if_not( begin, end, replaced );
                    if( begin == end ) {
                        break;
                    }
                    const auto next = std::find_if( begin, end, replaced );
                    drawn = draw_range( begin - world.batches.begin(), next - world.batches.begin() );
                    begin = next;
                }
            } else {
                drawn = draw_range( first, boundaries[i + 1] );
            }
        }
        if( drawn && draw_avatar && !merge_avatar_blends &&
            ( ( i == static_cast<size_t>( fp3d_gpu::mesh_pass::opaque ) && !resume.iris_player_opaque &&
                world.vrm_player_opacity >= 1.f ) ||
              ( i == blend_pass && !resume.iris_player_blended ) ) ) {
            drawn = player->draw( cmd, pass, world.camera, avatar_light, atmosphere, maps,
                                  *world.vrm_player_position, i == blend_pass, {}, resume.color_format,
                                  false, world.vrm_player_opacity, resume.replay_player_opaque,
                                  resume.linear_player_color );
        }
        // Opaque depth rejects the sky. Translucent geometry still blends over it.
        if( drawn && !resume.opaque_replay && i == static_cast<size_t>( fp3d_gpu::mesh_pass::opaque ) ) {
            if( sky && world.sky ) {
                auto layers = *world.sky;
                if( resume.iris_sky ) {
                    const auto &limits = *resume.iris_sky;
                    layers.star_cloud_mode[0] *= limits.background;
                    layers.star_cloud_mode[1] *= limits.clouds;
                    layers.star_cloud_mode[3] = ( limits.background ? 0.f : 1.f ) +
                                                ( limits.sun ? 0.f : 2.f ) + ( limits.moon ? 0.f : 4.f );
                }
                sky->draw( cmd, pass, layers );
            }
            if( background && world.unknown_background ) {
                const auto &draw = *world.unknown_background;
                const SDL_GPUViewport far_depth{ 0, 0, static_cast<float>( world.width ),
                                                 static_cast<float>( world.height ), 1, 1 };
                SDL_SetGPUViewport( pass, &far_depth );
                drawn = background->bind( cmd, pass, atlas, world.camera, instances ) &&
                        meshes.draw( pass, draw );
                SDL_GPUViewport normal_depth = far_depth;
                normal_depth.min_depth = 0;
                SDL_SetGPUViewport( pass, &normal_depth );
            }
        }
    }
    SDL_EndGPURenderPass( pass );
    // Iris has already rendered actors with material and depth data. Never
    // overwrite only colortex0 with a native sprite during deferred geometry.
    const bool replay_actor_bodies = !resume.iris_geometry_overlay;
    if( drawn && !opaque_only && !resume.behind_water && !resume.opaque_replay &&
        ( ( replay_actor_bodies && !world.priority_actors.empty() ) ||
          !world.priority_actor_badges.empty() ) ) {
        // Re-use visible slab geometry, respecting the existing cutaway.
        // Never clear the main world depth or reveal new snapshot entities.
        SDL_GPUDepthStencilTargetInfo actor_depth{};
        actor_depth.texture = target.actor_depth();
        if( !actor_depth.texture ) {
            return false;
        }
        actor_depth.clear_depth = 1.f;
        actor_depth.load_op = SDL_GPU_LOADOP_CLEAR;
        actor_depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
        actor_depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
        actor_depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
        color.load_op = SDL_GPU_LOADOP_LOAD;
        pass = SDL_BeginGPURenderPass( cmd, &color, 1, &actor_depth );
        if( !pass ) {
            return false;
        }
        const auto bind = [&]( fp3d_gpu::mesh_pass state ) {
            return pipelines[static_cast<size_t>( state )].bind( cmd, pass, atlas,
                    world.camera, instances, world.base_light, atmosphere, maps, pbr_atlas );
        };
        const auto draw = [&]( const batch &entry ) {
            meshes.vertex_constants( cmd, world.camera, world.base_light, entry.resident );
            return meshes.draw( pass, entry );
        };
        drawn = bind( fp3d_gpu::mesh_pass::actor_roof_mask );
        for( const auto &entry : world.batches ) {
            if( drawn && entry.actor_roof_occluder ) {
                drawn = draw( entry );
            }
        }
        if( replay_actor_bodies ) {
            drawn = drawn && bind( fp3d_gpu::mesh_pass::opaque );
            for( const auto &entry : world.priority_actors ) {
                if( drawn ) {
                    drawn = draw( entry );
                }
            }
        }
        drawn = drawn && bind( fp3d_gpu::mesh_pass::badges );
        for( const auto &entry : world.priority_actor_badges ) {
            if( drawn ) {
                drawn = draw( entry );
            }
        }
        SDL_EndGPURenderPass( pass );
    }
    if( drawn && iris_scene ) {
        *iris_scene = fp3d_iris::borrow_scene_images( target );
    }
    return drawn;
}

// The world capture writes opaque depth only. Both logical views initially
// borrow it; later Iris geometry writes a new version of depthtex0.
// Colortex and shadow inputs are supplied by the pack's own graph setup.
inline bool add_iris_world_images( SDL_Renderer *renderer, SDL_Texture *atlas,
                                  const fp3d_iris::borrowed_scene_images &scene,
                                  std::map<std::string, fp3d_iris::borrowed_graph_image> &images )
{
    if( !atlas || atlas->format != SDL_PIXELFORMAT_RGBA32 || atlas->w <= 0 || atlas->h <= 0 ) {
        return SDL_SetError( "Iris requires the native RGBA32 material atlas" );
    }
    auto *texture = fp3d_gpu::native_atlas( renderer, atlas );
    if( !texture || !scene.color.texture || !scene.depth.texture ) {
        return SDL_SetError( "Missing native Iris world textures" );
    }
    for( const char *name : { "worldColor:0", "depthtex0:0", "depthtex1:0", "worldAtlas:0" } ) {
        if( images.count( name ) ) {
            return SDL_SetError( "Conflicting Iris world texture: %s", name );
        }
    }
    images.emplace( "worldColor:0", scene.color );
    images.emplace( "depthtex0:0", scene.depth );
    images.emplace( "depthtex1:0", scene.depth );
    images.emplace( "worldAtlas:0", fp3d_iris::borrowed_graph_image{
        texture, { fp3d_gpu::scene_target::color_format(),
                   static_cast<Uint32>( atlas->w ), static_cast<Uint32>( atlas->h ) }
    } );
    return true;
}

// Prepared by the selected pack. GPU pipelines, samplers and imports remain
// live until the submit fence has retired.
struct iris_water_frame {
    const fp3d_iris::pack_fullscreen_graph &graph;
    const fp3d_iris::pack_properties &properties;
    const std::map<std::string, fp3d_iris::graph_image_spec> &output_specs;
    const std::map<std::string, fp3d_iris::borrowed_graph_image> &imports;
    const std::map<std::string, fp3d_iris::graphics_stage> &stages;
    const std::map<std::string, fp3d_iris::compute_stage> &compute;
    const fp3d_iris::shader_layout &water_vertex;
    const fp3d_iris::uniform_values &water_values;
    const fp3d_iris::material_id_map &materials;
    std::array<float, 2> water_lightmap;
};

template<typename Capture>
bool record_iris_water_frame( SDL_GPUCommandBuffer *cmd, const fp3d_gpu::scene_target &target,
                              SDL_Renderer *renderer, SDL_Texture *atlas, const prepared_world &world,
                              const world_meshes &meshes, const iris_water_frame &pack,
                              std::unique_ptr<fp3d_iris::pack_graph_images> &images, Capture capture )
{
    if( !fp3d_iris::has_pack_display_output( pack.graph ) ) {
        return false;
    }
    auto stages = pack.stages;
    const auto water = stages.find( "gbuffers_water" );
    const auto water_pass = std::find_if( pack.graph.passes.begin(), pack.graph.passes.end(),
    []( const fp3d_iris::graph_pass &pass ) {
        return pass.program == "gbuffers_water" && pass.kind == fp3d_iris::pass_kind::geometry;
    } );
    if( water == stages.end() || water_pass == pack.graph.passes.end() ) {
        return SDL_SetError( "Iris frame is missing gbuffers_water" );
    }
    const auto draws = bind_iris_water_draws( world, meshes, pack.water_vertex, pack.materials,
                       pack.water_values, pack.water_lightmap, water->second );
    if( !draws.error.empty() ) {
        return SDL_SetError( "%s", draws.error.c_str() );
    }
    if( !draws.missing.empty() ) {
        return SDL_SetError( "Unbound Iris water constant: %s", draws.missing.front().c_str() );
    }
    water->second.allow_empty_geometry = true;

    auto scene = fp3d_iris::borrow_scene_images( target );
    auto imports = pack.imports;
    if( !add_iris_world_images( renderer, atlas, scene, imports ) ) {
        return false;
    }
    images = fp3d_iris::prepare_pack_graph_images( target.device(), pack.graph, pack.properties,
             pack.output_specs, imports );
    if( !images || !capture( &scene ) ) {
        return false;
    }
    return fp3d_iris::record_gpu_graph( cmd, pack.graph.external, pack.graph.passes, pack.graph.output,
                                       images->textures.images(), stages, pack.compute, images->specs ) &&
           fp3d_iris::record_pack_display( cmd, pack.graph, *images, target );
}

class terrain_compute_pass
{
    public:
        explicit terrain_compute_pass( SDL_GPUDevice *device ) : device_( device ) {}
        ~terrain_compute_pass() {
            if( pipeline_ ) {
                SDL_ReleaseGPUComputePipeline( device_, pipeline_ );
            }
            for( auto *buffer : { instances_, commands_ } ) {
                if( buffer ) {
                    SDL_ReleaseGPUBuffer( device_, buffer );
                }
            }
        }

        bool stage( const prepared_world &world ) {
            if( !cache_.reuse_or_rebuild( world ) ) {
                inputs_committed_ = false;
                committed_planes_.reset();
            }
            const auto &inputs = cache_.inputs();
            if( inputs.blocks.empty() || !initialize() ) {
                return false;
            }
            // Only a submitted frame may make these buffers reusable.
            if( inputs_committed_ ) {
                return true;
            }
            const auto stage_input = [&]( auto &buffer, const auto &items, Uint32 limit ) {
                const auto bytes = static_cast<Uint32>( items.size() * sizeof( items.front() ) );
                return buffer.reserve( device_, bytes, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,
                                       limit * sizeof( items.front() ) ) &&
                       buffer.stage_delta( items.data(), bytes );
            };
            return stage_input( storage_[0], inputs.cells,
                                terrain_compute::max_blocks * terrain_compute::cells_per_block ) &&
                   stage_input( storage_[1], inputs.models, terrain_compute::max_blocks ) &&
                   stage_input( storage_[2], inputs.blocks, terrain_compute::max_blocks );
        }

        bool record_uploads( SDL_GPUCopyPass *copy ) {
            return inputs_committed_ ||
                   ( storage_[0].record_delta( copy ) && storage_[1].record_delta( copy ) &&
                     storage_[2].record_delta( copy ) );
        }

        bool dispatch( SDL_GPUCommandBuffer *cmd, const prepared_world &world ) {
            pending_planes_ = terrain_compute_planes( world );
            reused_dispatch_ = committed_planes_ && *committed_planes_ == pending_planes_;
            if( reused_dispatch_ ) {
                return true;
            }
            const auto &inputs = cache_.inputs();
            const terrain_compute::camera view{ pending_planes_,
                static_cast<Uint32>( inputs.cells.size() ), static_cast<Uint32>( inputs.models.size() ),
                static_cast<Uint32>( inputs.blocks.size() ), world.material_revision
            };
            return terrain_compute::record( cmd, pipeline_, view,
            { storage_[0].get(), storage_[1].get(), storage_[2].get() }, instances_, commands_ );
        }

        compute_draws draws() const {
            return { instances_, commands_, cache_.inputs().draw_indices };
        }

        Uint32 upload_bytes() const {
            return inputs_committed_ ? 0 :
                   storage_[0].delta_bytes() + storage_[1].delta_bytes() + storage_[2].delta_bytes();
        }

        bool reuses_gpu_inputs() const {
            return inputs_committed_;
        }

        bool reuses_dispatch() const {
            return reused_dispatch_;
        }

        void commit_dispatch() {
            committed_planes_ = pending_planes_;
        }

        void commit_uploads() {
            if( inputs_committed_ ) {
                return;
            }
            for( auto &buffer : storage_ ) {
                buffer.commit_delta();
            }
            inputs_committed_ = true;
        }

    private:
        bool initialize() {
            if( !attempted_ ) {
                attempted_ = true;
                pipeline_ = terrain_compute::create_pipeline( device_, fp3d_gpu_shader_bytes::terrain_compute,
                            sizeof( fp3d_gpu_shader_bytes::terrain_compute ) );
                if( pipeline_ ) {
                    SDL_GPUBufferCreateInfo info{};
                    info.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_BUFFERUSAGE_VERTEX;
                    info.size = terrain_compute::max_blocks * terrain_compute::cells_per_block *
                                sizeof( fp3d_gpu::mesh_instance );
                    instances_ = SDL_CreateGPUBuffer( device_, &info );
                    info.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_BUFFERUSAGE_INDIRECT;
                    info.size = terrain_compute::max_blocks * sizeof( SDL_GPUIndexedIndirectDrawCommand );
                    commands_ = SDL_CreateGPUBuffer( device_, &info );
                }
                if( !pipeline_ || !instances_ || !commands_ ) {
                    DebugLog( D_WARNING, D_MAIN ) << "fp3d: optional terrain compute unavailable: " << SDL_GetError();
                }
            }
            return pipeline_ && instances_ && commands_;
        }

        SDL_GPUDevice *device_;
        SDL_GPUComputePipeline *pipeline_ = nullptr;
        SDL_GPUBuffer *instances_ = nullptr;
        SDL_GPUBuffer *commands_ = nullptr;
        bool attempted_ = false;
        bool inputs_committed_ = false;
        bool reused_dispatch_ = false;
        std::optional<std::array<terrain_compute::vec4, 6>> committed_planes_;
        std::array<terrain_compute::vec4, 6> pending_planes_{};
        std::array<fp3d_gpu::upload_buffer, 3> storage_;
        terrain_compute_input_cache cache_;
};

// Cull only camera-visible Iris terrain draws, retaining the instance and light
// buffers verbatim. Shadow passes must always consume the original commands.
class iris_frustum_pass
{
    public:
        explicit iris_frustum_pass( SDL_GPUDevice *device ) : device_( device ) {}
        ~iris_frustum_pass() {
            if( output_ ) {
                SDL_ReleaseGPUBuffer( device_, output_ );
            }
            if( pipeline_ ) {
                SDL_ReleaseGPUComputePipeline( device_, pipeline_ );
            }
        }
        struct bound {
            terrain_compute::vec4 center{}, extent{};
        };
        struct camera {
            std::array<terrain_compute::vec4, 6> planes;
            std::array<Uint32, 4> counts;
        };
        static_assert( sizeof( bound ) == 32 && sizeof( camera ) == 112 );

        bool stage( const prepared_world &world ) {
            if( !world.resident_geometry || !world.resident_instance_count || world.batches.empty() ||
                world.batches.size() > 16384 || world.opaque_batches > world.batches.size() ) {
                return false;
            }
            const size_t size = ( world.resident_pages ? world.resident_pages->size() : 0 ) +
                                world.resident_instances.size();
            if( !size || size > SDL_MAX_UINT32 / sizeof( fp3d_gpu::mesh_instance ) ) {
                return false;
            }
            if( geometry_ != world.resident_geometry ) {
                geometry_ = world.resident_geometry;
                models_.clear();
            }
            bounds_.assign( world.batches.size(), {} );
            unsigned candidates = 0;
            for( size_t i = 0; i < world.opaque_batches; ++i ) {
                const auto &draw = world.batches[i];
                // Arbitrary pack vertex transformations, entities, water,
                // foliage and DH geometry are intentionally left untouched.
                if( !draw.resident || !draw.iris_terrain_material || !draw.iris_terrain_solid ||
                    draw.iris_plant_exposed || draw.iris_water || draw.horizons || draw.iris_basic ||
                    draw.iris_model_id || draw.iris_ground_decal || draw.shadow_caster != iris_caster::unclassified ||
                    !draw.instance_count || draw.instance_count > 256 || draw.first_instance >= size ||
                    draw.instance_count > size - draw.first_instance ) {
                    continue;
                }
                const auto key = std::make_pair( draw.first_index, draw.index_count );
                auto model = models_.find( key );
                if( model == models_.end() ) {
                    model = models_.emplace( key, terrain_compute::make_model( *geometry_,
                                             draw.first_index, draw.index_count, {}, 0.f ) ).first;
                }
                if( model->second ) {
                    bounds_[i] = { model->second->center, model->second->half_extent };
                    bounds_[i].extent[3] = 1.f;
                    ++candidates;
                }
            }
            if( !candidates || !initialize() ) {
                return false;
            }
            view_ = { terrain_compute_planes( world ), { static_cast<Uint32>( bounds_.size() ),
                       static_cast<Uint32>( size ), 0, 0 } };
            const Uint32 bytes = bounds_.size() * sizeof( bound );
            return input_.reserve( device_, bytes, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ ) &&
                   input_.stage_delta( bounds_.data(), bytes );
        }

        bool record_upload( SDL_GPUCopyPass *copy ) {
            return input_.record_delta( copy );
        }
        SDL_GPUBuffer *record( SDL_GPUCommandBuffer *cmd, SDL_GPUBuffer *original, SDL_GPUBuffer *instances ) {
            if( !original || !instances || !output_ || !pipeline_ ) {
                return nullptr;
            }
            SDL_GPUStorageBufferReadWriteBinding output{};
            output.buffer = output_;
            auto *pass = SDL_BeginGPUComputePass( cmd, nullptr, 0, &output, 1 );
            if( !pass ) {
                return nullptr;
            }
            SDL_BindGPUComputePipeline( pass, pipeline_ );
            const std::array<SDL_GPUBuffer *, 3> inputs{ original, instances, input_.get() };
            SDL_BindGPUComputeStorageBuffers( pass, 0, inputs.data(), inputs.size() );
            SDL_PushGPUComputeUniformData( cmd, 0, &view_, sizeof( view_ ) );
            SDL_DispatchGPUCompute( pass, view_.counts[0], 1, 1 );
            SDL_EndGPUComputePass( pass );
            return output_;
        }
        void commit() { input_.commit_delta(); }

    private:
        bool initialize() {
            if( !attempted_ ) {
                attempted_ = true;
                SDL_GPUComputePipelineCreateInfo info{};
                info.code = fp3d_iris::frustum_compute_shader;
                info.code_size = sizeof( fp3d_iris::frustum_compute_shader );
                info.entrypoint = "main";
                info.format = SDL_GPU_SHADERFORMAT_DXIL;
                info.num_readonly_storage_buffers = 3;
                info.num_readwrite_storage_buffers = 1;
                info.num_uniform_buffers = 1;
                info.threadcount_x = 64;
                info.threadcount_y = info.threadcount_z = 1;
                pipeline_ = SDL_CreateGPUComputePipeline( device_, &info );
                if( pipeline_ ) {
                    SDL_GPUBufferCreateInfo buffer{};
                    buffer.size = 16384 * sizeof( SDL_GPUIndexedIndirectDrawCommand );
                    buffer.usage = SDL_GPU_BUFFERUSAGE_INDIRECT | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
                    output_ = SDL_CreateGPUBuffer( device_, &buffer );
                }
            }
            return pipeline_ && output_;
        }
        SDL_GPUDevice *device_;
        SDL_GPUComputePipeline *pipeline_ = nullptr;
        SDL_GPUBuffer *output_ = nullptr;
        bool attempted_ = false;
        fp3d_gpu::upload_buffer input_;
        std::shared_ptr<const fp3d_geometry::mesh> geometry_;
        std::map<std::pair<Uint32, Uint32>, std::optional<terrain_compute::model>> models_;
        std::vector<bound> bounds_;
        camera view_{};
};

struct occlusion_inputs {
    std::vector<fp3d_gpu::occlusion::candidate> candidates;
    std::vector<Uint32> occluders;
    unsigned candidate_count = 0;
};

inline occlusion_inputs prepare_occlusion( const prepared_world &world )
{
    if( world.batches.empty() || world.batches.size() > fp3d_gpu::occlusion::max_draws ) {
        return {};
    }
    const auto terrain = prepare_terrain_compute( world );
    occlusion_inputs result;
    result.candidates.resize( world.batches.size() );
    const fp3d_gpu::occlusion::viewport view{ world.width, world.height,
        static_cast<Uint32>( world.batches.size() )
    };
    constexpr size_t occluder_limit = 16;
    for( size_t i = 0; i < terrain.blocks.size(); ++i ) {
        const auto &block = terrain.blocks[i];
        const std::array<float, 3> center{
            block.center[0] + world.resident_to_scene[0], block.center[1] + world.resident_to_scene[1],
            block.center[2] + world.resident_to_scene[2]
        };
        const auto projected = fp3d_gpu::occlusion::project( world.camera, center,
        { block.half_extent[0], block.half_extent[1], block.half_extent[2] }, view );
        if( !projected.eligible ) {
            continue;
        }
        const auto draw = terrain.draw_indices[i];
        // A paged floor has a single quad. Walls provide a small set of
        // occluders that also remain in the normal opaque pass.
        if( terrain.models[block.model_index].index_count > 6 && result.occluders.size() < occluder_limit ) {
            result.occluders.push_back( draw );
        } else {
            result.candidates[draw] = projected;
            ++result.candidate_count;
        }
    }
    return result;
}

class occlusion_pass
{
    public:
        explicit occlusion_pass( SDL_GPUDevice *device ) : device_( device ) {}
        ~occlusion_pass() {
            for( auto *pipeline : { reduce_, filter_ } ) {
                if( pipeline ) {
                    SDL_ReleaseGPUComputePipeline( device_, pipeline );
                }
            }
            for( auto *buffer : { tiles_, filtered_ } ) {
                if( buffer ) {
                    SDL_ReleaseGPUBuffer( device_, buffer );
                }
            }
            if( sampler_ ) {
                SDL_ReleaseGPUSampler( device_, sampler_ );
            }
        }

        bool stage( const prepared_world &world ) {
            inputs_ = prepare_occlusion( world );
            if( !inputs_.candidate_count || inputs_.occluders.empty() || !initialize() ) {
                return false;
            }
            constexpr auto stride = sizeof( fp3d_gpu::occlusion::candidate );
            const auto size = static_cast<Uint32>( inputs_.candidates.size() * stride );
            return candidates_.reserve( device_, size, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,
                                        fp3d_gpu::occlusion::max_draws * stride ) &&
                   candidates_.stage( inputs_.candidates.data(), size );
        }

        bool record_upload( SDL_GPUCopyPass *copy ) {
            return candidates_.record( copy );
        }

        SDL_GPUBuffer *record( SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *depth, SDL_GPUTexture *atlas,
                               const prepared_world &world, const world_meshes &meshes,
                               const fp3d_gpu::textured_pipeline &depth_pipeline, SDL_GPUBuffer *original ) const {
            SDL_GPUDepthStencilTargetInfo target{};
            target.texture = depth;
            target.clear_depth = 1;
            target.load_op = SDL_GPU_LOADOP_CLEAR;
            target.store_op = SDL_GPU_STOREOP_STORE;
            target.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
            target.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
            auto *pass = SDL_BeginGPURenderPass( cmd, nullptr, 0, &target );
            if( !pass ) {
                return nullptr;
            }
            bool drawn = meshes.resident && depth_pipeline.bind( cmd, pass, atlas, world.camera,
                         meshes.resident_instances, world.base_light );
            if( drawn ) {
                meshes.vertex_constants( cmd, world.camera, world.base_light, true );
                for( const Uint32 draw : inputs_.occluders ) {
                    drawn = meshes.resident->draw_indirect( pass, original, 1,
                            draw * sizeof( SDL_GPUIndexedIndirectDrawCommand ) );
                    if( !drawn ) {
                        break;
                    }
                }
            }
            SDL_EndGPURenderPass( pass );
            const fp3d_gpu::occlusion::viewport view{ world.width, world.height,
                static_cast<Uint32>( inputs_.candidates.size() )
            };
            return drawn && fp3d_gpu::occlusion::record( cmd, view, { reduce_, filter_, depth, sampler_,
                    tiles_, candidates_.get(), original, filtered_ } ) ? filtered_ : nullptr;
        }

        unsigned candidate_count() const {
            return inputs_.candidate_count;
        }

    private:
        bool initialize() {
            if( !attempted_ ) {
                attempted_ = true;
                const auto make_buffer = [&]( Uint32 size, SDL_GPUBufferUsageFlags usage ) {
                    SDL_GPUBufferCreateInfo info{};
                    info.size = size;
                    info.usage = usage;
                    return SDL_CreateGPUBuffer( device_, &info );
                };
                reduce_ = fp3d_gpu::occlusion::create_pipeline( device_, fp3d_gpu_shader_bytes::occlusion_reduce,
                          sizeof( fp3d_gpu_shader_bytes::occlusion_reduce ), true );
                filter_ = fp3d_gpu::occlusion::create_pipeline( device_, fp3d_gpu_shader_bytes::occlusion_filter,
                          sizeof( fp3d_gpu_shader_bytes::occlusion_filter ), false );
                if( reduce_ && filter_ ) {
                    constexpr auto side = fp3d_gpu::occlusion::max_extent / fp3d_gpu::occlusion::tile_size;
                    tiles_ = make_buffer( side * side * sizeof( Uint32 ), SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ |
                                          SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE );
                    filtered_ = make_buffer( fp3d_gpu::occlusion::max_draws * sizeof( SDL_GPUIndexedIndirectDrawCommand ),
                                             SDL_GPU_BUFFERUSAGE_INDIRECT | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE );
                    SDL_GPUSamplerCreateInfo info{};
                    info.min_filter = info.mag_filter = SDL_GPU_FILTER_NEAREST;
                    info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
                    info.address_mode_u = info.address_mode_v = info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
                    sampler_ = SDL_CreateGPUSampler( device_, &info );
                }
                if( !ready() ) {
                    DebugLog( D_WARNING, D_MAIN ) << "fp3d: optional depth occlusion unavailable: " << SDL_GetError();
                }
            }
            return ready();
        }

        bool ready() const {
            return reduce_ && filter_ && tiles_ && filtered_ && sampler_;
        }

        SDL_GPUDevice *device_;
        bool attempted_ = false;
        SDL_GPUComputePipeline *reduce_ = nullptr;
        SDL_GPUComputePipeline *filter_ = nullptr;
        SDL_GPUBuffer *tiles_ = nullptr;
        SDL_GPUBuffer *filtered_ = nullptr;
        SDL_GPUSampler *sampler_ = nullptr;
        fp3d_gpu::upload_buffer candidates_;
        occlusion_inputs inputs_;
};

// Both slots live on the SDL renderer's device. A native submission is
// queued after SDL presented the previous texture, so its fence also covers
// that previous SDL sample. Keep presenting the latest frame while it is busy.
class live_world
{
    public:
        explicit live_world( SDL_Renderer *renderer, bool request_compute = false,
                             bool request_occlusion = false ) :
            renderer_( renderer ), device_( SDL_GetGPURendererDevice( renderer ) ), player_( device_ ),
            auxiliary_readback_( device_ ), terrain_compute_( device_ ), iris_frustum_( device_ ), occlusion_( device_ ) {
            const char *driver = SDL_GetGPUDeviceDriver( device_ );
            const bool d3d12 = driver && std::string_view( driver ) == "direct3d12";
            iris_frustum_enabled_ = d3d12;
            terrain_compute_enabled_ = request_compute && d3d12;
            occlusion_enabled_ = request_occlusion && d3d12 && !terrain_compute_enabled_;
        }

        ~live_world() {
            SDL_FlushRenderer( renderer_ );
            if( SDL_WaitForGPUIdle( device_ ) ) {
                timestamps_.collect_completed();
            }
            if( filtered_atlas_ ) {
                SDL_ReleaseGPUTexture( device_, filtered_atlas_ );
            }
            if( fence_ ) {
                SDL_ReleaseGPUFence( device_, fence_ );
            }
            for( auto *texture : { shadow_maps_.beam, shadow_maps_.sun, shadow_maps_.far_sun,
                                   shadow_maps_.point } ) {
                if( texture ) {
                    SDL_ReleaseGPUTexture( device_, texture );
                }
            }
        }

        bool ready() const {
            if( failed_ || !fence_ ) {
                return !failed_;
            }
            return completion_.check( [&] {
                const bool sampling = fp3d_regression::sampling_gpu_buffers();
                const auto started = sampling ? SDL_GetPerformanceCounter() : 0;
                const bool complete = SDL_QueryGPUFence( device_, fence_ );
                if( sampling ) {
                    fp3d_regression::stage_sample( complete ? "gpu_fence_poll_ready" : "gpu_fence_poll_pending",
                                                  ( SDL_GetPerformanceCounter() - started ) * 1000.0 /
                                                  SDL_GetPerformanceFrequency() );
                }
                return complete;
            }, [&] { timestamps_.collect_completed(); } );
        }

        bool update_player( const std::string &selection, const fp3d_player_model::locomotion_input &motion,
                            const fp3d_player_model::face_view &face, const fp3d_player_model::secondary_view &secondary,
                            const fp3d_player_model::placement_frame &placement,
                            const fp3d_player_model::player_display &display ) {
            return player_.update( selection, motion, face, secondary, placement, display );
        }

        fp3d_player_model::player_renderer &avatar_renderer() {
            return player_;
        }

        void reload_player_model( bool populate_disk ) {
            player_.reload_selection( populate_disk );
        }

        void preload_player_model( const std::string &selection ) {
            player_.preload( selection );
        }

        void advance_player_preload( const std::string &selection ) {
            player_.advance_preload( selection );
        }

        const fp3d_player_model::model *player_resource() const {
            return player_.active_resource();
        }

        bool player_activity_available( fp3d_player_model::activity_action action ) const {
            return player_.activity_available( action );
        }

        void reset_player_playback() {
            player_.reset_playback();
        }

        fp3d_player_model::player_frame_stamp player_frame_stamp() const {
            return player_.frame_stamp();
        }

        bool player_has_transparent_materials() const {
            return player_.has_transparent_materials();
        }

        fp3d_gpu::preparation_mode preparation( bool materials_current ) {
            return failed_ ? fp3d_gpu::preparation_mode::defer :
                   preparation_.choose( ready(), materials_current );
        }

        void collect_auxiliary( bool background ) {
            if( fence_ && ready() ) {
                auxiliary_readback_.collect_completed( background );
            }
        }

        void invalidate_iris_camera_history() {
            iris_history_.reset();
        }

        void hide() {
            visible_ = false;
            invalidate_iris_camera_history();
            upscale_history_.clear();
            framegen_order_.clear();
            upscale_backend_.invalidate_generation();
        }

        fp3d_upscale::method experimental_upscaler( std::string_view configured ) {
            static const std::string_view requested = []() -> std::string_view {
                const char *value = SDL_getenv( "CDDA_FP3D_EXPERIMENTAL_UPSCALER" );
                return value ? value : "";
            }();
            using method = fp3d_upscale::method;
            const auto choice = requested.empty() ? configured : requested;
            const method selected = choice == "fsr2" ? method::fsr2 :
                                    choice == "fsr3" ? method::fsr3 : method::off;
            if( upscale_selected_ != selected ) {
                upscale_selected_ = selected;
                upscale_failed_ = false;
                upscale_history_.clear();
            }
            if( upscale_failed_ ) {
                return method::off;
            }
            if( selected != method::off && !upscale_backend_.available( selected, device_ ) ) {
                SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: experimental FSR unavailable: %s", SDL_GetError() );
                upscale_failed_ = true;
                return method::off;
            }
            return selected;
        }

        bool framegen_available() {
            if( framegen_failed_ ) {
                return false;
            }
            if( !upscale_backend_.generation_available( device_ ) ) {
                SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: FSR frame generation unavailable: %s",
                             SDL_GetError() );
                framegen_failed_ = true;
                return false;
            }
            return true;
        }

        bool begin_framegen_presentation( bool eligible ) {
            showing_generated_ = visible_ && framegen_order_.begin( eligible, ready() );
            return showing_generated_;
        }

        bool finish_framegen_presentation( bool displayed ) {
            const bool selected = showing_generated_;
            showing_generated_ = false;
            if( framegen_order_.finish( displayed ) && selected ) {
                ++framegen_presentations_;
                if( framegen_presentations_ == 1 || framegen_presentations_ == 8 ) {
                    DebugLog( D_INFO, D_MAIN ) << "fp3d: FSR 3.1 generated midpoint presented "
                                              << framegen_presentations_;
                }
            }
            return selected;
        }

        SDL_Texture *presentation_texture() const {
            const auto &slot = slots_[current_];
            return showing_generated_ && slot.generated ? slot.generated->wrapped() : texture();
        }

        void prepare_upscaler( prepared_world &world, fp3d_upscale::method effect,
                              fp3d_upscale::dimensions display, unsigned view_mode, bool reset,
                              bool framegen ) {
            if( effect == fp3d_upscale::method::off && !framegen ) {
                return;
            }
            world.upscale_view = fp3d_upscale::camera_frame{ world.camera, world.iris_shadow_anchor,
                                     { world.width, world.height }, display, SDL_GetTicks(), view_mode,
                                     effect, reset, framegen };
            world.upscale_input = upscale_history_.prepare( *world.upscale_view );
            world.camera = world.upscale_input->raster;
        }

        SDL_Texture *texture() const {
            if( !visible_ ) {
                return nullptr;
            }
            const auto &slot = slots_[current_];
            return slot.upscale_ready && slot.upscale ? slot.upscale->presentation() : slot.target.color();
        }

        bool showing_iris() const {
            return visible_ && slots_[current_].iris_post.uniform_time.has_value();
        }

        bool supports_iris_temporal( std::uint64_t active_revision ) const {
            return active_revision && iris_frame_revision() == active_revision &&
                   iris_post_.supports_external_upscale();
        }

        bool showing_world_hand() const {
            return visible_ && slots_[current_].world_hand;
        }

        bool showing_iris_hand() const {
            return visible_ && slots_[current_].iris_hand;
        }

        const prepared_world::horizons_draws &horizons_draws() const {
            return horizons_draws_;
        }

        std::uint64_t iris_frame_revision() const {
            return showing_iris() ? slots_[current_].iris_post.revision : 0;
        }

        bool iris_slots_ready( std::uint64_t revision ) const {
            return iris_frame_revision() == revision &&
                   std::all_of( slots_.begin(), slots_.end(), [&]( const auto &slot ) {
                return slot.iris_post.uniform_time && slot.iris_post.revision == revision &&
                       slot.width == slots_[current_].width && slot.height == slots_[current_].height;
            } );
        }

        void disable_iris_draw_route_cache_for_qa() {
            iris_draw_route_cache_enabled_ = false;
            iris_material_lookup_cache_enabled_ = false;
        }

        std::array<unsigned, 2> iris_draw_route_cache_stats() const {
            return { iris_draw_routes_.hits, iris_draw_routes_.misses };
        }

        bool wait_for_current_frame() const {
            if( !fence_ ) {
                return false;
            }
            return completion_.check( [&] {
                fp3d_regression::turn_probe waiting( "gpu_loading_fence_wait" );
                return SDL_WaitForGPUFences( device_, true, &fence_, 1 );
            }, [&] { timestamps_.collect_completed(); } );
        }

        void request_iris_trace( const std::string &prefix, float yaw, float pitch ) {
            trace_request_ = iris_trace_request{ prefix, yaw, pitch };
        }

        bool prepare_resident_iris_lights( const prepared_world &world, const tripoint_abs_ms &origin,
                                          const fp3d_iris::light_volume_snapshot &volume ) {
            const char *driver = SDL_GetGPUDeviceDriver( device_ );
            return ready() && driver && std::string_view( driver ) == "direct3d12" &&
                   stage_resident_iris_compute( device_, resident_light_compute_, world, origin, volume );
        }

        // Called only after SDL_RenderPresent submitted SDL's atlas writes and
        // composition. Downloads recorded here are consumed on a later frame.
        struct iris_frame_source {
            const fp3d_snapshot::scene_snapshot &scene;
            const fp3d_camera::pose &camera;
            fp3d_iris::world_clock clock;
            std::array<int, 2> eye_brightness{};
            bool camera_transition = false;
            std::optional<bool> camera_underwater = std::nullopt;
        };

        fp3d_gpu::submission_result submit( const prepared_world &world, const iris_water_frame *iris = nullptr,
                                            const fp3d_shaderpacks::iris_compile_state *compiled = nullptr,
                                            const iris_frame_source *source = nullptr ) {
            using result = fp3d_gpu::submission_result;
            fp3d_regression::turn_probe timing( "gpu_submit_preflight" );
            fp3d_regression::draw_probe draws( fp3d_regression::sampling_gpu_buffers() );
            if( !ready() || world.material_revision != fp3d_materials::revision() ) {
                return result::skipped;
            }
            auto *material_atlas = fp3d_materials::gpu_colour_atlas( renderer_ );
            auto *atlas = fp3d_gpu::native_atlas( renderer_, material_atlas );
            if( !atlas ) {
                return result::failed;
            }
            if( !initialize_pipelines() ) {
                failed_ = true;
                hide();
                return result::failed;
            }

            // SDL owns the render-target atlas and allocates only level zero.
            // The 64x64 slots stay aligned through level six (one texel/slot).
            if( !filtered_atlas_ && material_atlas->w == 2048 && material_atlas->h == 2048 ) {
                SDL_GPUTextureCreateInfo info{};
                info.type = SDL_GPU_TEXTURETYPE_2D;
                info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
                info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
                info.width = info.height = 2048;
                info.layer_count_or_depth = 1;
                info.num_levels = 7;
                filtered_atlas_ = SDL_CreateGPUTexture( device_, &info );
            }
            // Appending a material preserves the geometry revision.
            const size_t atlas_slots = fp3d_materials::atlas_slot_count();
            const bool refresh_atlas = filtered_atlas_ && ( atlas_revision_ != world.material_revision ||
                                       atlas_slots_ != atlas_slots );

            const unsigned next = 1 - current_;
            auto &slot = slots_[next];
            slot.iris_images.reset();
            slot.iris_post.depth_history = {};
            slot.upscale_ready = false;
            bool generated = false;
            bool have_temporal_inputs = false;
            if( !world.upscale_view || !world.upscale_view->framegen ) {
                slot.generated.reset();
                upscale_backend_.invalidate_generation();
            }
            if( !world.upscale_view ) {
                slot.upscale.reset();
            }
            if( slot.width != world.width || slot.height != world.height ) {
                slot.iris_post.images.reset();
                slot.target.reset();
                if( !slot.target.initialize( renderer_, world.width, world.height, true ) ) {
                    slot.width = slot.height = 0;
                    return result::failed;
                }
                slot.width = world.width;
                slot.height = world.height;
            }
            bool iris_post_ready = false;
            if( compiled && !iris && !world.basic_native_lighting ) {
                SDL_ClearError();
                iris_post_ready = iris_post_.update( device_, *compiled );
                if( !iris_post_ready && *SDL_GetError() ) {
                    const std::string error = SDL_GetError();
                    fp3d_shaderpacks::report_iris_gpu_frame( compiled->revision, false, error );
                    SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris native fallback: %s", error.c_str() );
                    fp3d_shaderpacks::request_ordinary_iris_after_dh_failure( compiled->revision, error );
                }
            }
            timing.stage( "gpu_submit_stage_mesh" );
            const bool measure_uploads = fp3d_regression::sampling_gpu_buffers();
            const auto stage_begin = measure_uploads ? SDL_GetTicksNS() : 0;
            const bool has_dynamic = !world.geometry.indices.empty();
            const bool mesh_tangents = iris_post_ready && iris_post_.uses_mesh_tangents();
            const bool update_resident = world.resident_geometry &&
                                         ( resident_source_ != world.resident_geometry ||
                                           ( mesh_tangents && !resident_mesh_.tangent_buffer() ) );
            if( update_resident ) {
                resident_source_.reset();
                if( !resident_mesh_.stage( device_, *world.resident_geometry, true, mesh_tangents ) ) {
                    return result::failed;
                }
            }
            const bool dynamic_instances = !world.instances.empty();
            const bool static_instances = world.resident_instance_count != 0;
            if( ( has_dynamic && !slot.mesh.stage( device_, world.geometry, true, mesh_tangents ) ) ||
                !stage_instances( device_, world.instances, slot.instances, true ) ||
                !stage_resident_instances( device_, world, resident_instances_ ) ||
                !stage_draws( device_, world, slot.commands, &slot.retained_draws, occlusion_enabled_ || iris_frustum_enabled_ ) ) {
                return result::failed;
            }
            const auto stage_end = measure_uploads ? SDL_GetTicksNS() : 0;
            const bool stage_terrain_lights = iris_post_ready && iris_post_.uses_opaque_geometry() &&
                    stage_iris_terrain_lights( device_, world.iris_terrain_lights[0], slot.terrain_lights[0] ) &&
                    stage_iris_terrain_lights( device_, world.iris_terrain_lights[1], slot.terrain_lights[1] );
            std::array<bool, 2> iris_pbr_staged{};
            const auto &iris_pbr_requested = iris_post_.uses_pbr_atlases();
            const bool iris_pbr = iris_post_ready && ( iris_pbr_requested[0] || iris_pbr_requested[1] );
            if( iris_pbr ) {
                for( size_t i = 0; i < iris_pbr_atlases_.size(); ++i ) {
                    iris_pbr_staged[i] = iris_pbr_requested[i] &&
                                         iris_pbr_atlases_[i].stage( device_, world.material_revision,
                                                 fp3d_materials::auxiliary_tiles() );
                }
            }
            const auto auxiliary_slots = iris_pbr && !auxiliary_readback_.busy() ?
                                         fp3d_materials::iris_auxiliary_slots() : std::vector<unsigned>{};
            const fp3d_iris::graph_image_spec atlas_spec{
                slot.target.color_format(), static_cast<Uint32>( material_atlas->w ),
                static_cast<Uint32>( material_atlas->h )
            };
            const bool queue_auxiliary = auxiliary_readback_.prepare( auxiliary_slots );
            const bool iris_frustum_staged = iris_frustum_enabled_ && iris_post_ready &&
                                             iris_post_.uses_opaque_geometry() && iris_frustum_.stage( world );
            const bool compute_staged = terrain_compute_enabled_ && terrain_compute_.stage( world );
            const bool occlusion_staged = occlusion_enabled_ && slot.target.sampleable_depth() &&
                                          occlusion_.stage( world ) && initialize_shadow_caster();
            fp3d_gpu::shadow_maps maps;
            if( world.atmosphere.beam_index_and_texel[0] > 0 ) {
                maps.beam = shadow_texture( shadow_maps_.beam, beam_attempted_, fp3d_gpu::beam_shadow_size );
            }
            if( world.atmosphere.point_index_and_texel[0] > 0 ) {
                const Uint32 size = fp3d_gpu::point_shadow_face_size;
                maps.point = shadow_texture( shadow_maps_.point, point_attempted_, 3 * size, 2 * size );
            }
            timing.stage( "gpu_submit_record" );
            auto *cmd = SDL_AcquireGPUCommandBuffer( device_ );
            if( !cmd ) {
                return result::failed;
            }
            const bool time_gpu = fp3d_regression::draw_probe::active() &&
                                  fp3d_regression::gpu_timestamps_requested();
            if( time_gpu && timestamps_.begin( device_, cmd, fp3d_regression::gpu_queries::lookup( device_ ) ) ) {
                draws.timestamps = &timestamps_;
            }
            std::array<fp3d_iris::borrowed_graph_image, 2> iris_pbr_images{};
            for( size_t i = 0; i < iris_pbr_atlases_.size(); ++i ) {
                if( iris_pbr_staged[i] && iris_pbr_atlases_[i].record_clear( cmd ) ) {
                    iris_pbr_images[i] = { iris_pbr_atlases_[i].texture(),
                        { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, static_cast<Uint32>( material_atlas->w ),
                          static_cast<Uint32>( material_atlas->h ) }
                    };
                }
            }
            // Keep both timestamp commands outside SDL's copy pass. This
            // includes auxiliary readback and atlas copies, but not mipmaps.
            const bool time_copy = draws.timestamps && draws.timestamps->begin_copy( cmd );
            auto *copy = SDL_BeginGPUCopyPass( cmd );
            if( !copy ) {
                SDL_CancelGPUCommandBuffer( cmd );
                return result::failed;
            }
            const auto copy_begin = measure_uploads ? SDL_GetTicksNS() : 0;
            const bool uploaded = ( !update_resident || resident_mesh_.record( copy ) ) &&
                                  ( !has_dynamic || slot.mesh.record( copy ) ) &&
                                  ( !dynamic_instances || slot.instances.record_delta( copy ) ) &&
                                  ( !static_instances || resident_instances_.record_delta( copy ) ) &&
                                  slot.commands.record_delta( copy );
            std::array<SDL_GPUBuffer *, 2> terrain_lights{};
            if( uploaded && stage_terrain_lights ) {
                for( size_t i = 0; i < terrain_lights.size(); ++i ) {
                    if( !world.iris_terrain_lights[i].empty() && slot.terrain_lights[i].record_delta( copy ) ) {
                        terrain_lights[i] = slot.terrain_lights[i].get();
                    }
                }
            }
            if( uploaded && queue_auxiliary ) {
                auxiliary_readback_.record( copy, atlas, auxiliary_slots );
            }
            for( size_t i = 0; i < iris_pbr_atlases_.size(); ++i ) {
                if( uploaded && iris_pbr_images[i].texture ) {
                    iris_pbr_atlases_[i].record( copy );
                }
            }
            const bool gpu_lights_requested = uploaded && stage_terrain_lights && world.iris_gpu_resident_lights;
            const bool gpu_lights_uploaded = gpu_lights_requested && resident_light_compute_.record_uploads( copy );
            const bool compute_uploaded = uploaded && compute_staged && terrain_compute_.record_uploads( copy );
            const bool occlusion_uploaded = uploaded && occlusion_staged && occlusion_.record_upload( copy );
            const bool iris_frustum_uploaded = uploaded && iris_frustum_staged && iris_frustum_.record_upload( copy );
            if( refresh_atlas ) {
                const SDL_GPUTextureLocation from{ atlas, 0, 0, 0, 0, 0 };
                const SDL_GPUTextureLocation to{ filtered_atlas_, 0, 0, 0, 0, 0 };
                SDL_CopyGPUTextureToTexture( copy, &from, &to, 2048, 2048, 1, false );
            }
            SDL_EndGPUCopyPass( copy );
            if( time_copy ) {
                draws.timestamps->end_stage( false );
            }
            if( refresh_atlas ) {
                SDL_GenerateMipmapsForGPUTexture( cmd, filtered_atlas_ );
            }
            if( filtered_atlas_ ) {
                atlas = filtered_atlas_;
            }
            const auto copy_end = measure_uploads ? SDL_GetTicksNS() : 0;
            const bool resident_instances_changed = static_instances && resident_instances_.delta_bytes() != 0;
            const bool gpu_lights_reused = gpu_lights_uploaded &&
                                           resident_light_compute_.can_reuse_output( resident_instances_changed );
            const bool gpu_lights_ready = gpu_lights_uploaded &&
                                          ( gpu_lights_reused ||
                                            resident_light_compute_.dispatch( cmd, resident_instances_.get() ) );
            if( gpu_lights_requested && !gpu_lights_ready ) {
                resident_light_compute_.disable();
                SDL_CancelGPUCommandBuffer( cmd );
                return result::failed;
            }
            if( gpu_lights_ready ) {
                terrain_lights[1] = resident_light_compute_.output();
            }
            auto *iris_camera_commands = iris_frustum_uploaded ? iris_frustum_.record( cmd, slot.commands.get(),
                                         resident_instances_.get() ) : nullptr;
            const bool compute_ready = compute_uploaded && terrain_compute_.dispatch( cmd, world );
            const auto compute = terrain_compute_.draws();
            const world_meshes meshes{ slot.mesh, world.resident_geometry ? &resident_mesh_ : nullptr,
                                       world.resident_to_scene, dynamic_instances ? slot.instances.get() : nullptr,
                                       static_instances ? resident_instances_.get() : nullptr };
            auto *initial_instances = dynamic_instances ? meshes.dynamic_instances : meshes.resident_instances;
            auto *filtered = occlusion_uploaded ? occlusion_.record( cmd, slot.target.depth(), atlas, world,
                             meshes, shadow_caster_, slot.commands.get() ) : nullptr;
            const auto record_map = [&]( SDL_GPUTexture *depth,
                                         const fp3d_gpu_camera_math::matrix4 &matrix, bool point = false,
                                         bool sunlight = false ) {
                return !depth || record_shadow( cmd, depth, matrix, world, atlas, shadow_caster_,
                                                meshes, initial_instances, slot.commands.get(), point,
                                                iris || ( iris_post_ready && iris_post_.uses_water() ), sunlight, &player_,
                                                sunlight && iris_post_ready ? &iris_post_.properties().shadow_draws : nullptr );
            };
            const auto record_sun = [&]() {
                if( world.atmosphere.sun_direction_strength[3] <= 0 ) {
                    return true;
                }
                maps.sun = shadow_texture( shadow_maps_.sun, sun_attempted_, fp3d_gpu::sun_shadow_size );
                if( maps.sun && !world.basic_native_lighting ) {
                    maps.far_sun = shadow_texture( shadow_maps_.far_sun, far_sun_attempted_,
                                                   fp3d_gpu::far_sun_shadow_size );
                }
                const auto &sun_matrix = maps.far_sun ? world.atmosphere.sun_clip_from_world :
                                         world.single_sun_clip_from_world;
                return record_map( maps.sun, sun_matrix, false, true ) &&
                       record_map( maps.far_sun, world.atmosphere.far_sun_clip_from_world, false, true );
            };
            const bool iris_selected = ( compiled || source ) && fp3d_shaderpacks::selected_iris_pack().source;
            const bool draw_projectiles = world.projectile_count && slot.target.sampleable_depth() &&
                                          initialize_projectiles();
            const bool retain_depth = world.upscale_input || draw_projectiles ||
                                      ( iris_post_ready && iris_post_.needs_depth() );
            static const bool compare_native_sun = SDL_getenv( "CDDA_FP3D_PLAYER_QA_NATIVE_SUN" ) != nullptr;
            // Let a real entity shader light PMX and MToon surfaces. A basic
            // color pass cannot replace their native materials. Keep outlines
            // and authored translucent layers in the ordered native overlay.
            const bool authored_avatar = world.vrm_player_position && player_.iris_uses_native_materials();
            const bool avatar_blends = world.vrm_player_position && player_.has_transparent_materials();
            const auto entity_program = world.vrm_player_position && iris_post_ready ?
                                        iris_post_.model_program( iris_caster::entity ) : std::string_view{};
            const bool opaque_avatar = world.vrm_player_visible && world.vrm_player_opacity >= 1.f;
            // A pack with the required entity routes already has the avatar in its sun map.
            // Keep the native maps available for fallback and native blended materials.
            const bool defer_native_sun = world.atmosphere.sun_direction_strength[3] > 0 &&
                                          !iris && iris_post_ready &&
                                          iris_post_.uses_opaque_geometry() && iris_post_.uses_shadow() &&
                                          iris_post_.properties().shadow_draws.player && world.vrm_player_position &&
                                          world.vrm_player_opacity >= 1.f &&
                                          ( !world.vrm_player_visible || ( !entity_program.empty() && !avatar_blends ) ) &&
                                          !iris_post_.shadow_program( false, iris_caster::entity ).empty() &&
                                          !compare_native_sun;
            if( !uploaded ||
                !record_map( maps.beam, world.atmosphere.beam_clip_from_world ) ||
                !record_map( maps.point, world.point_faces[0], true ) ||
                ( !defer_native_sun && !record_sun() ) ) {
                SDL_CancelGPUCommandBuffer( cmd );
                return result::failed;
            }
            const auto capture = [&]( fp3d_iris::borrowed_scene_images *scene, bool opaque_only = false,
                                      world_pass_targets resume = {}, const fp3d_iris::scene_post *terrain = nullptr,
                                      const scene_pipelines *pipelines = nullptr ) {
                return record_world( cmd, slot.target, world, atlas, pipelines ? *pipelines : pipelines_, meshes,
                                     initial_instances, filtered ? filtered : slot.commands.get(), maps, &sky_,
                                     retain_depth, nullptr, &unknown_background_,
                                     compute_ready ? &compute : nullptr, scene, opaque_only, resume, terrain, &player_ );
            };
            bool iris_drawn = false;
            if( iris ) {
                SDL_ClearError();
                iris_drawn = record_iris_water_frame( cmd, slot.target, renderer_, material_atlas, world,
                                                     meshes, *iris, slot.iris_images, capture );
                const std::string error = iris_drawn ? "" : SDL_GetError();
                if( iris_error_ != error && !error.empty() ) {
                    SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris native fallback: %s", error.c_str() );
                }
                iris_error_ = error;
            } else {
                iris_error_.clear();
            }
            bool repeated_iris_error = false;
            const auto report_iris_post = [&]( bool shown ) {
                const std::string error = shown ? "" : SDL_GetError();
                repeated_iris_error = !error.empty() && iris_post_error_ == error;
                if( iris_post_error_ != error && !error.empty() ) {
                    SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris native fallback: %s", error.c_str() );
                }
                iris_post_error_ = error;
                return shown;
            };
            const float shader_time = static_cast<float>( SDL_GetTicks() / 1000.0 );
            const bool iris_temporal_depth = iris_post_ready && world.upscale_view &&
                                             iris_post_.supports_external_upscale();
            const bool iris_external_upscale = iris_temporal_depth &&
                                               world.upscale_view->effect != fp3d_upscale::method::off;
            const auto &iris_pose_camera = world.upscale_view ? world.upscale_view->clip : world.camera;
            const auto iris_frame = iris_post_ready && source ?
                                    iris_history_.prepare( source->scene, source->camera, iris_pose_camera,
                                            world.width, world.height, world.overhead, source->clock,
                                            compiled->revision, source->eye_brightness, world.lightning_flash,
                                            source->camera_transition, source->camera_underwater ) :
                                    std::nullopt;
            const auto *previous_iris = iris_frame ? &slots_[current_].iris_post : nullptr;
            const bool retain_render_history = iris_frame && iris_frame->previous.has_value();
            const std::array<float, 4> empty_avatar_bounds{ 1.f, 1.f, 0.f, 0.f };
            auto avatar_bounds = empty_avatar_bounds;
            if( iris_post_ready && iris_post_.supports_external_upscale() && !iris_external_upscale ) {
                avatar_bounds = world.vrm_player_visible && world.vrm_player_position ?
                                player_.history_screen_bounds( world.camera, *world.vrm_player_position,
                                        world.width, world.height ) : world.iris_avatar_sprite_bounds;
            }
            std::optional<fp3d_iris::stage_trace> stage_trace;
            if( trace_request_ && iris_frame &&
                std::abs( source->camera.yaw - trace_request_->yaw ) < .01f &&
                std::abs( source->camera.pitch - trace_request_->pitch ) < .01f ) {
                stage_trace.emplace( device_, cmd, world.width, world.height );
            }
            const bool iris_dh = iris_post_ready && iris_post_.uses_dh();
            const auto scene_uniforms = [&]() {
                auto values = iris_frame ?
                              iris_scene_uniforms( *iris_frame, fp3d_camera::near_clip, world.far_clip ) :
                              iris_camera_uniforms( iris_pose_camera, fp3d_camera::near_clip, world.far_clip );
                if( iris_frame ) {
                    values.emplace( "heldItemId", std::vector<std::int32_t>{
                        iris_post_.held_item_id( source->scene.held_item_type )
                    } );
                }
                if( iris_post_ready && iris_post_.supports_external_upscale() ) {
                    const auto &previous_bounds = retain_render_history ?
                                                  slots_[current_].iris_avatar_bounds : empty_avatar_bounds;
                    values.emplace( "cata_iris_avatar_bounds",
                                    std::vector<float>( avatar_bounds.begin(), avatar_bounds.end() ) );
                    values.emplace( "cata_iris_previous_avatar_bounds",
                                    std::vector<float>( previous_bounds.begin(), previous_bounds.end() ) );
                    const size_t count = iris_external_upscale ? 0 : world.iris_actor_count;
                    const auto &prior = slots_[current_];
                    const size_t previous_count = !iris_external_upscale && retain_render_history ?
                                                  prior.iris_actor_count : 0;
                    values.emplace( "cata_iris_actor_counts", std::vector<std::int32_t>{
                        static_cast<std::int32_t>( count ), static_cast<std::int32_t>( previous_count ), 0, 0
                    } );
                    for( size_t i = 0; i < iris_actor_history_limit; ++i ) {
                        const auto key = std::to_string( i );
                        const auto &now = i < count ? world.iris_actor_bounds[i] : empty_avatar_bounds;
                        const auto &before = i < previous_count ? prior.iris_actor_bounds[i] : empty_avatar_bounds;
                        values.emplace( "cata_iris_actor_bounds_" + key,
                                        std::vector<float>( now.begin(), now.end() ) );
                        values.emplace( "cata_iris_previous_actor_bounds_" + key,
                                        std::vector<float>( before.begin(), before.end() ) );
                    }
                }
                if( iris_dh ) {
                    values.emplace( "cata_iris_near_water_bounds", std::vector<float>(
                                        world.near_water_bounds.begin(), world.near_water_bounds.end() ) );
                    constexpr float dh_near = 8.f;
                    const auto projection = iris_camera_uniforms( iris_pose_camera, dh_near, world.far_clip );
                    const auto previous = iris_frame && iris_frame->previous ?
                                          iris_camera_uniforms( iris_frame->previous->clip_from_scene,
                                                  dh_near, world.far_clip ) : projection;
                    if( !projection.empty() && !previous.empty() ) {
                        values.emplace( "dhProjection", projection.at( "gbufferProjection" ) );
                        values.emplace( "dhProjectionInverse", projection.at( "gbufferProjectionInverse" ) );
                        values.emplace( "cata_iris_dh_inverse_far", projection.at( "gbufferProjectionInverse" ) );
                        if( const auto near = values.find( "gbufferProjectionInverse" ); near != values.end() ) {
                            values.emplace( "cata_iris_dh_inverse_near", near->second );
                        }
                        values.emplace( "dhPreviousProjection", previous.at( "gbufferProjection" ) );
                    }
                    values.emplace( "dhNearPlane", std::vector<float>{ dh_near } );
                    values.emplace( "dhFarPlane", std::vector<float>{ world.far_clip } );
                    values.emplace( "dhRenderDistance", std::vector<std::int32_t>{ world.horizons_distance } );
                }
                if( iris_external_upscale ) {
                    const auto &jitter = world.upscale_input->jitter;
                    const auto &previous = world.upscale_input->previous_jitter;
                    apply_iris_raster_jitter( values, jitter, world.width, world.height,
                                              "gbufferProjection", "gbufferProjectionInverse" );
                    apply_iris_raster_jitter( values, previous, world.width, world.height,
                                              "gbufferPreviousProjection" );
                    apply_iris_raster_jitter( values, jitter, world.width, world.height,
                                              "dhProjection", "dhProjectionInverse" );
                    apply_iris_raster_jitter( values, jitter, world.width, world.height,
                                              "dhProjection", "cata_iris_dh_inverse_far" );
                    apply_iris_raster_jitter( values, jitter, world.width, world.height,
                                              "gbufferProjection", "cata_iris_dh_inverse_near" );
                    apply_iris_raster_jitter( values, previous, world.width, world.height,
                                              "dhPreviousProjection" );
                }
                return values;
            };
            const bool iris_water = iris_post_ready && iris_post_.uses_water();
            const bool sample_iris_water = iris_water && fp3d_regression::iris_water_qa_sampling();
            const bool sample_water_depth = sample_iris_water && fp3d_regression::iris_water_qa_depth_requested();
            const auto release_depth_readback = [this]( SDL_GPUTransferBuffer *buffer ) {
                SDL_ReleaseGPUTransferBuffer( device_, buffer );
            };
            std::unique_ptr<SDL_GPUTransferBuffer, decltype( release_depth_readback )> water_depth_readback(
                nullptr, release_depth_readback );
            unsigned iris_water_instances = 0;
            const bool iris_terrain = iris_post_ready && iris_post_.uses_opaque_geometry();
            const bool iris_shadow = iris_post_ready && iris_post_.uses_shadow();
            const bool iris_weather = iris_post_ready && iris_post_.uses_weather();
            const bool iris_hand = iris_post_ready && iris_post_.uses_hand();
            const bool iris_translucent_entities = iris_post_ready && iris_post_.uses_translucent_entities();
            std::string_view player_program;
            std::string_view player_shadow_program;
            std::string_view player_blended_shadow_program;
            std::vector<fp3d_player_model::iris_draw> player_draws;
            std::vector<fp3d_player_model::iris_draw> player_blended_draws;
            std::vector<fp3d_player_model::iris_draw> player_blended_color_draws;
            std::uint8_t player_iris_passes = 0;
            bool player_iris_geometry_prepared = false;
            if( iris_post_ready && world.vrm_player_position ) {
                // Keep a camera fade and native world/actor interleaving in the
                // native overlay. Only authored BLEND materials enter the pack.
                const bool pack_blend = avatar_blends && !authored_avatar && iris_translucent_entities &&
                                        opaque_avatar && world.sorted_blend_depths.empty();
                if( opaque_avatar ) {
                    player_program = entity_program;
                    if( player_program.empty() && !authored_avatar && iris_post_.uses_basic() ) {
                        player_program = "gbuffers_basic";
                    }
                }
                if( iris_shadow && iris_post_.properties().shadow_draws.player ) {
                    player_shadow_program = iris_post_.shadow_program( false, iris_caster::entity );
                    player_blended_shadow_program = iris_post_.shadow_program( true, iris_caster::entity );
                    if( player_blended_shadow_program.empty() ) {
                        player_blended_shadow_program = player_shadow_program;
                    }
                }
                if( !player_program.empty() || !player_shadow_program.empty() ||
                    !player_blended_shadow_program.empty() || pack_blend ) {
                    if( player_.prepare_iris_geometry( cmd, *world.vrm_player_position, world.vrm_player_light ) ) {
                        player_iris_geometry_prepared = true;
                        if( !player_program.empty() || !player_shadow_program.empty() ) {
                            player_draws = player_.iris_draws();
                        }
                        if( avatar_blends && !player_blended_shadow_program.empty() ) {
                            player_blended_draws = player_.iris_draws( true );
                        }
                        if( pack_blend ) {
                            player_blended_color_draws = player_.iris_draws( true, &world.camera,
                                                         *world.vrm_player_position );
                        }
                        iris_player_geometry_warned_ = false;
                    } else if( !iris_player_geometry_warned_ ) {
                        SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: Iris VRM geometry fallback: %s", SDL_GetError() );
                        iris_player_geometry_warned_ = true;
                    }
                }
            }
            const bool iris_player_opaque = !player_program.empty() && !player_draws.empty();
            const bool iris_player_blended = !player_blended_color_draws.empty();
            bool hand_bound = false;
            bool native_hands = false;
            const auto draw_native_hands = [&]() {
                return world.model_hands && record_model_hands( cmd, slot.target, world, player_,
                        meshes, atlas, pipelines_[static_cast<size_t>( fp3d_gpu::mesh_pass::opaque )] );
            };
            std::string_view hand_program;
            if( iris_post_ready && source && world.model_hands ) {
                hand_program = iris_post_.hand_program();
                if( hand_program.empty() ) {
                    hand_program = iris_post_.model_program( iris_caster::entity );
                }
                if( !hand_program.empty() &&
                    !player_.prepare_iris_hands( cmd, world.vrm_player_light & 0xffu ) ) {
                    SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: Iris hand geometry fallback: %s", SDL_GetError() );
                    hand_program = {};
                }
            }
            std::array<unsigned, 3> dh_draws{};
            bool dh_depth_recorded = false;
            bool dh_depth_sampled = false;
            if( iris_water || iris_terrain || iris_shadow || iris_weather || iris_hand || iris_dh ||
                iris_translucent_entities ) {
                SDL_ClearError();
                auto *draw_routes = compiled && iris_draw_route_cache_enabled_ ? &iris_draw_routes_ : nullptr;
                if( draw_routes ) {
                    fp3d_regression::turn_probe probe( "iris_draw_route_keys" );
                    draw_routes->begin( world, compiled->revision );
                }
                {
                    fp3d_regression::turn_probe lookup_timing( "iris_render_material_lookup" );
                    const auto revision = compiled ? std::optional<std::uint64_t>( compiled->revision ) :
                                          std::nullopt;
                    if( !iris_material_lookup_cache_enabled_ || !revision ||
                        iris_render_material_revision_ != revision || !iris_render_block_materials_ ) {
                        const auto &rules = iris_post_.properties().materials;
                        const auto block = rules.find( "block.properties" );
                        if( block == rules.end() ) {
                            iris_render_block_materials_.emplace( std::vector<fp3d_iris::material_rule>{} );
                        } else {
                            iris_render_block_materials_.emplace( block->second );
                        }
                        fp3d_iris::virtual_material water;
                        water.shader_id = "minecraft:water";
                        water.surface = fp3d_iris::material_surface::water;
                        iris_render_shadow_water_ = iris_render_block_materials_->resolve( water ).value_or( -1 );
                        iris_render_material_revision_ = revision;
                    }
                }
                const auto &materials = *iris_render_block_materials_;
                const auto bind_water = [&]( const fp3d_iris::shader_layout &layout,
                const fp3d_iris::uniform_values &values, fp3d_iris::graphics_stage &stage ) {
                    const auto bound = bind_iris_water_draws( world, meshes, layout, materials, values,
                                       {}, stage, true, iris_dh );
                    if( !bound.error.empty() ) {
                        return SDL_SetError( "%s", bound.error.c_str() );
                    }
                    if( !bound.missing.empty() ) {
                        return SDL_SetError( "Unbound Iris water constant: %s", bound.missing.front().c_str() );
                    }
                    if( sample_iris_water ) {
                        iris_water_instances = bound.water_instances;
                    }
                    return true;
                };
                const auto bind_opaque = [&]( std::string_view name, const fp3d_iris::shader_layout &layout,
                const fp3d_iris::shader_layout &fragment, const fp3d_iris::uniform_values &values,
                fp3d_iris::graphics_stage &stage ) {
                    water_draw_binding bound;
                    if( name == "dh_terrain" || name == "dh_water" ) {
                        const bool water = name == "dh_water";
                        bound = bind_iris_dh_draws( world, meshes, layout, &fragment, values, stage, water );
                        dh_draws[water ? 1 : 0] = stage.draws.size();
                    } else if( fp3d_shaderpacks::is_iris_hand_program( name ) ) {
                        if( world.iris_hand && source && name == iris_post_.hand_program() ) {
                            bound = bind_iris_hand_draw( *world.iris_hand, meshes, layout, fragment, values, stage,
                                                        source->eye_brightness,
                                                        iris_post_.held_item_id( source->scene.held_item_type ),
                                                        name == "gbuffers_hand_water" );
                            hand_bound = !stage.draws.empty();
                        }
                    } else if( name == "gbuffers_entities_translucent" ) {
                        bound = append_iris_player( player_blended_color_draws, layout, &fragment, values, stage,
                                                    world.vrm_player_material, false, true );
                    } else if( name == "gbuffers_weather" ) {
                        bound = bind_iris_weather_draws( world, meshes, layout, values, stage );
                    } else {
                        stage.indexed_commands = iris_camera_commands ? iris_camera_commands : slot.commands.get();
                        stage.indexed_commands_filtered = iris_camera_commands != nullptr;
                        fp3d_regression::turn_probe route_timing( "iris_bind_opaque_draws" );
                        bound = bind_iris_opaque_draws( world, meshes, layout, fragment, values, stage,
                                                      terrain_lights, iris_post_, name, draw_routes );
                        if( bound.error.empty() && bound.missing.empty() && name == player_program ) {
                            bound = append_iris_player( player_draws, layout, &fragment, values, stage,
                                                        world.vrm_player_material, false );
                            if( !player_draws.empty() ) {
                                player_iris_passes |= 1;
                            }
                        }
                    }
                    if( source && world.model_hands && name == hand_program &&
                        bound.error.empty() && bound.missing.empty() ) {
                        const auto &hands = *world.model_hands;
                        auto frame = values;
                        iris_hand_camera( frame, hands );
                        const auto &light = source->eye_brightness;
                        const int item = iris_post_.held_item_id( source->scene.held_item_type );
                        const bool translucent = name == "gbuffers_hand_water";
                        if( world.view_item ) {
                            bound = bind_iris_hand_draw( *world.view_item, meshes, layout, fragment, frame, stage,
                                                        light, item, translucent, iris_hand ? nullptr : terrain_lights[0] );
                        }
                        frame["cata_iris_lightmap"] = std::vector<float>{ static_cast<float>( light[0] ),
                                                       static_cast<float>( light[1] ) };
                        frame["renderStage"] = std::vector<std::int32_t>{ translucent ? 23 : 16 };
                        frame["currentRenderedItemId"] = std::vector<std::int32_t>{ item };
                        using fp3d_player_model::avatar_hand;
                        const auto before = stage.draws.size();
                        for( const bool blend : { false, true } ) {
                            for( const auto side : { avatar_hand::left, avatar_hand::right } ) {
                                const auto &offset = side == avatar_hand::left ? hands.left : hands.right;
                                auto draws = player_.iris_draws( blend, nullptr, offset, side );
                                if( iris_hand ) {
                                    // Dedicated hand shaders take a lightmap uniform. Slot 2 is the tangent.
                                    for( auto &draw : draws ) {
                                        draw.geometry.instance_light = nullptr;
                                    }
                                }
                                if( !draws.empty() && bound.error.empty() && bound.missing.empty() ) {
                                    iris_hand_camera( frame, hands, side );
                                    bound = append_iris_player( draws, layout, &fragment, frame, stage,
                                                                world.vrm_player_material, false, false, true );
                                }
                            }
                        }
                        hand_bound = stage.draws.size() > before;
                    }
                    if( !bound.error.empty() ) {
                        return SDL_SetError( "Iris %.*s: %s", static_cast<int>( name.size() ), name.data(),
                                             bound.error.c_str() );
                    }
                    if( !bound.missing.empty() ) {
                        return SDL_SetError( "Unbound Iris %.*s constant: %s",
                                             static_cast<int>( name.size() ), name.data(),
                                             bound.missing.front().c_str() );
                    }
                    return true;
                };
                const auto bind_shadow = [&]( std::string_view name, const fp3d_iris::shader_layout &layout,
                const fp3d_iris::uniform_values &values, fp3d_iris::graphics_stage &stage ) {
                    if( name == "dh_shadow" ) {
                        const auto bound = bind_iris_dh_draws( world, meshes, layout,
                                           iris_post_.fragment_layout( name ), values, stage, false, true );
                        dh_draws[2] = stage.draws.size();
                        if( !bound.error.empty() || !bound.missing.empty() ) {
                            return SDL_SetError( "Iris DH shadow: %s", bound.error.empty() ?
                                                 bound.missing.front().c_str() : bound.error.c_str() );
                        }
                        return true;
                    }
                    stage.indexed_commands = slot.commands.get();
                    fp3d_regression::turn_probe route_timing( "iris_bind_shadow_draws" );
                    auto bound = bind_iris_shadow_draws( world, meshes, layout, values, stage, iris_post_, name,
                                                        iris_render_shadow_water_, draw_routes );
                    const bool opaque_avatar = name == player_shadow_program && !player_draws.empty();
                    const bool blended_avatar = name == player_blended_shadow_program && !player_blended_draws.empty();
                    if( bound.error.empty() && bound.missing.empty() && ( opaque_avatar || blended_avatar ) ) {
                        const auto *fragment = layout.compute ? nullptr : iris_post_.fragment_layout( name );
                        if( fragment && !stage.draws.empty() ) {
                            auto base = fp3d_iris::pack_frame_uniforms( *fragment, values );
                            if( base.error.empty() && base.missing.empty() && !base.bytes.empty() ) {
                                stage.draw_fragment_constants.append( std::move( base.bytes ) );
                                for( size_t i = 1; i < stage.draws.size(); ++i ) {
                                    stage.draw_fragment_constants.repeat_last();
                                }
                            }
                        }
                        if( opaque_avatar ) {
                            bound = append_iris_player( player_draws, layout, fragment, values, stage,
                                                        world.vrm_player_material, true );
                        }
                        if( blended_avatar && bound.error.empty() && bound.missing.empty() ) {
                            bound = append_iris_player( player_blended_draws, layout, fragment, values, stage,
                                                        world.vrm_player_material, true );
                        }
                        if( !layout.compute ) {
                            player_iris_passes |= 2;
                        }
                    }
                    if( !bound.error.empty() ) {
                        return SDL_SetError( "%s", bound.error.c_str() );
                    }
                    if( !bound.missing.empty() ) {
                        return SDL_SetError( "Unbound Iris shadow constant: %s", bound.missing.front().c_str() );
                    }
                    return true;
                };
                fp3d_iris::borrowed_scene_images scene;
                fp3d_iris::scene_post::water_overlays restore_native_opaque;
                const auto opaque_end = world.batches.begin() + world.opaque_batches;
                const bool replay_authored_avatar = authored_avatar && opaque_avatar && !iris_player_opaque;
                const auto linear_authored_avatar = [&]( SDL_GPUTextureFormat format ) {
                    return authored_avatar && ( format == SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT ||
                            format == SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT ||
                            format == SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT );
                };
                if( replay_authored_avatar || std::any_of( world.batches.begin(), opaque_end, [&]( const batch &entry ) {
                    return ( !iris_water || !entry.iris_water ) &&
                           shore_geometry_visible( entry.shore, iris_water ) &&
                           iris_opaque_program( entry, iris_post_ ).empty();
                } ) ) {
                    restore_native_opaque = [&]( SDL_GPUTexture *color, SDL_GPUTexture *depth,
                    SDL_GPUTextureFormat format ) {
                        auto &pipeline = opaque_replays_[format];
                        return initialize_opaque_replay( device_, pipeline, format ) &&
                               capture( iris_water ? &scene : nullptr, true,
                                        { color, depth, nullptr, nullptr, false, &pipeline, nullptr, false,
                                          false, false, format, iris_dh, false, replay_authored_avatar,
                                          linear_authored_avatar( format ) }, &iris_post_ );
                    };
                }
                const fp3d_iris::borrowed_graph_image world_atlas{
                    atlas, atlas_spec
                };
                const auto overlays = [&]( SDL_GPUTexture *color, SDL_GPUTexture *depth,
                SDL_GPUTextureFormat format ) {
                    if( world.opaque_batches == world.batches.size() && world.priority_actor_badges.empty() &&
                        !world.vrm_player_visible ) {
                        return true;
                    }
                    const auto *pipelines = iris_overlay_pipelines( format );
                    return pipelines && capture( nullptr, false, { color, depth, nullptr, nullptr, iris_weather,
                                                 nullptr, nullptr, iris_water && world.has_iris_glass, true,
                                                 iris_player_opaque, format, iris_dh, iris_player_blended,
                                                 false, linear_authored_avatar( format ) },
                                                 nullptr, pipelines );
                };
                fp3d_iris::scene_post::water_background background;
                if( world.blend_end > world.badge_end ) {
                    background = [&]( SDL_GPUTexture *color, SDL_GPUTexture *opaque_depth,
                    SDL_GPUTexture *water_depth, SDL_GPUTextureFormat format ) {
                        auto &pipeline = behind_water_[format];
                        return initialize_behind_water( device_, pipeline, format ) &&
                               capture( nullptr, false, { color, opaque_depth, water_depth, &pipeline, iris_weather,
                                         nullptr, nullptr, iris_water && world.has_iris_glass, false,
                                         false, format, iris_dh } );
                    };
                }
                auto values = scene_uniforms();
                if( iris_shadow ) {
                    const auto sun = iris_shadow_direction( world.iris_sun );
                    values.merge( iris_shadow_uniforms( fp3d_gpu_camera_math::sun_shadow_clip_from_world(
                                      sun, world.iris_shadow_anchor, iris_shadow_radius, iris_post_.shadow_resolution() ),
                                      source ? source->camera.eye : fp3d_camera::offset{ 0.f, 0.f, 0.f } ) );
                }
                fp3d_iris::scene_post::stage_observer observe_water_depth;
                if( sample_water_depth ) {
                    observe_water_depth = [&]( const fp3d_iris::graph_pass &pass,
                    const fp3d_iris::pack_graph_images &images ) {
                        if( pass.program != "gbuffers_water" ) {
                            return true;
                        }
                        const auto opaque = std::find_if( pass.reads.begin(), pass.reads.end(), []( const std::string &name ) {
                            return name.compare( 0, 10, "depthtex1:" ) == 0;
                        } );
                        const std::array<std::string, 3> planes{ pass.depth_load,
                            opaque == pass.reads.end() ? pass.depth_load : *opaque, pass.depth_write
                        };
                        for( const auto &name : planes ) {
                            const auto spec = images.specs.find( name );
                            if( spec == images.specs.end() || spec->second.format != SDL_GPU_TEXTUREFORMAT_D32_FLOAT ||
                                spec->second.width != world.width || spec->second.height != world.height ) {
                                return true;
                            }
                        }
                        const Uint32 bytes = world.width * world.height * sizeof( float );
                        const SDL_GPUTransferBufferCreateInfo info{ SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, 3 * bytes, 0 };
                        water_depth_readback.reset( SDL_CreateGPUTransferBuffer( device_, &info ) );
                        if( !water_depth_readback ) {
                            return true;
                        }
                        auto *copy = SDL_BeginGPUCopyPass( cmd );
                        if( !copy ) {
                            water_depth_readback.reset();
                            return true;
                        }
                        for( Uint32 i = 0; i < planes.size(); ++i ) {
                            SDL_GPUTextureRegion region{};
                            region.texture = images.textures.images().at( planes[i] );
                            region.w = world.width;
                            region.h = world.height;
                            region.d = 1;
                            const SDL_GPUTextureTransferInfo transfer{ water_depth_readback.get(), i * bytes,
                                                                       region.w, region.h };
                            SDL_DownloadFromGPUTexture( copy, &region, &transfer );
                        }
                        SDL_EndGPUCopyPass( copy );
                        return true;
                    };
                }
                fp3d_iris::scene_post::stage_observer observe_stage;
                if( stage_trace ) {
                    observe_stage = [&]( const fp3d_iris::graph_pass &pass,
                    const fp3d_iris::pack_graph_images &images ) {
                        for( const auto &name : pass.writes ) {
                            const auto attachment = name.substr( 0, name.find( ':' ) );
                            if( attachment == "colortex0" || attachment == "display" ||
                                ( pass.program == "deferred1" && attachment == "colortex9" ) ||
                                ( pass.program == "deferred2" && attachment == "colortex11" ) ) {
                                stage_trace->record( pass.program, name, images.textures.images().at( name ),
                                                     images.specs.at( name ) );
                            }
                        }
                        if( pass.program == "deferred4" ) {
                            for( const auto &name : pass.reads ) {
                                if( name.compare( 0, 10, "depthtex1:" ) == 0 ) {
                                    stage_trace->record( pass.program, name, images.textures.images().at( name ),
                                                         images.specs.at( name ) );
                                }
                            }
                        }
                        return !observe_water_depth || observe_water_depth( pass, images );
                    };
                } else {
                    observe_stage = std::move( observe_water_depth );
                }
                if( iris_dh ) {
                    observe_stage = [&, observe = std::move( observe_stage )]( const fp3d_iris::graph_pass &pass,
                    const fp3d_iris::pack_graph_images &images ) {
                        const auto written_depth = []( const std::string &name ) {
                            constexpr std::string_view prefix = "dhDepthTex0:";
                            return name.compare( 0, prefix.size(), prefix ) == 0 && name != "dhDepthTex0:0";
                        };
                        if( ( pass.program == "dh_terrain" && dh_draws[0] ) ||
                            ( pass.program == "dh_water" && dh_draws[1] ) ) {
                            dh_depth_recorded |= written_depth( pass.depth_write );
                        }
                        if( dh_depth_recorded && !dh_depth_sampled &&
                            pass.kind == fp3d_iris::pass_kind::fullscreen ) {
                            dh_depth_sampled = std::any_of( pass.reads.begin(), pass.reads.end(), written_depth ) ||
                                               std::any_of( pass.vertex_reads.begin(), pass.vertex_reads.end(), written_depth );
                        }
                        return !observe || observe( pass, images );
                    };
                }
                world_pass_targets iris_targets;
                iris_targets.iris_sky = &compiled->native_sky;
                iris_targets.iris_player_opaque = iris_player_opaque;
                iris_targets.iris_player_blended = iris_player_blended;
                iris_targets.replace_horizons = iris_dh;
                const bool captured = capture( iris_water ? &scene : nullptr, iris_water || iris_terrain ||
                                               iris_weather || iris_hand || iris_dh || iris_translucent_entities,
                                               iris_targets, iris_terrain || iris_dh ? &iris_post_ : nullptr );
                if( captured && hand_program.empty() ) {
                    native_hands = draw_native_hands();
                }
                iris_drawn = captured && iris_post_.record( cmd, slot.target, slot.iris_post, shader_time, std::move( values ),
                                     world_atlas, bind_water, overlays, background, bind_opaque, bind_shadow,
                                     previous_iris, retain_render_history, observe_stage, restore_native_opaque,
                                     iris_pbr_images, iris_external_upscale, iris_temporal_depth );
                const std::uint8_t expected_player_passes = opaque_avatar ? 3 : 2;
                if( defer_native_sun && player_iris_passes != expected_player_passes ) {
                    iris_drawn = SDL_SetError( "Iris entity or shadow route unavailable for the player" );
                }
                report_iris_post( iris_drawn );
            }
            if( defer_native_sun && !iris_drawn && !record_sun() ) {
                SDL_CancelGPUCommandBuffer( cmd );
                return result::failed;
            }
            if( !iris_drawn && !capture( nullptr ) ) {
                SDL_CancelGPUCommandBuffer( cmd );
                return result::failed;
            }
            if( !iris_drawn ) {
                native_hands = false;
            }
            if( iris_post_ready && !iris_water && !iris_terrain && !iris_shadow && !iris_weather && !iris_hand &&
                !iris_translucent_entities && !iris_dh ) {
                SDL_ClearError();
                native_hands = draw_native_hands();
                iris_drawn = iris_post_.record( cmd, slot.target, slot.iris_post, shader_time, scene_uniforms(),
                                               {}, {}, {}, {}, {}, {}, previous_iris, retain_render_history,
                                               {}, {}, iris_pbr_images, iris_external_upscale, iris_temporal_depth );
                report_iris_post( iris_drawn );
            } else if( !iris_post_ready ) {
                slot.iris_post.images.reset();
                iris_post_error_.clear();
            }
            if( !record_actor_readability( cmd, slot.target, world, atlas, pipelines_, meshes,
                                           initial_instances ) ) {
                SDL_CancelGPUCommandBuffer( cmd );
                return result::failed;
            }
            if( draw_projectiles && !projectiles_.draw( cmd, slot.target, world.projectiles,
                    world.projectile_count ) ) {
                SDL_ClearError();
            }
            const bool drew_hands = native_hands || ( iris_drawn && hand_bound ) || draw_native_hands();
            if( stage_trace && iris_drawn ) {
                stage_trace->record( "world-output", "scene", slot.target.native_color(),
                                     { slot.target.color_format(), world.width, world.height } );
            }
            if( world.upscale_input && world.upscale_view ) {
                timing.stage( "gpu_submit_upscale" );
                SDL_ClearError();
                const auto effect = world.upscale_view->effect;
                const bool needs_upscale = effect != fp3d_upscale::method::off;
                auto *temporal_depth = iris_drawn ? slot.iris_post.upscale_depth : slot.target.depth();
                if( auto temporal = record_temporal_inputs( cmd, slot, world, temporal_depth ) ) {
                    have_temporal_inputs = true;
                    if( needs_upscale ) {
                        slot.upscale_ready = upscale_backend_.record( effect, *temporal );
                    }
                    if( world.upscale_view->framegen && source && ( !needs_upscale || slot.upscale_ready ) ) {
                        timing.stage( "gpu_submit_framegen" );
                        generated = record_framegen( *temporal, slot, *source );
                    }
                }
                if( needs_upscale && !slot.upscale_ready ) {
                    upscale_failed_ = true;
                    SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: experimental FSR fell back: %s",
                                 SDL_GetError() );
                }
            }
            if( time_gpu ) {
                timestamps_.finish();
            }
            timing.stage( "gpu_submit_driver" );
            auto *submitted = SDL_SubmitGPUCommandBufferAndAcquireFence( cmd );
            timing.stage( "gpu_submit_commit" );
            if( !submitted ) {
                failed_ = true;
                hide();
                return result::failed;
            }
            // A cancelled command buffer must retry the copy on the next frame.
            if( refresh_atlas ) {
                atlas_revision_ = world.material_revision;
                atlas_slots_ = atlas_slots;
            }
            if( player_iris_geometry_prepared ) {
                player_.iris_geometry_submitted();
            }
            if( fence_ ) {
                SDL_ReleaseGPUFence( device_, fence_ );
            }
            fence_ = submitted;
            completion_.submitted();
            if( time_gpu || !draws.iris_passes.empty() ) {
                fp3d_regression::sample_world_submission( draws, time_gpu ? timestamps_.submitted() : nullptr );
            }
            framegen_order_.publish( generated );
            if( have_temporal_inputs &&
                ( slot.upscale_ready || world.upscale_view->effect == fp3d_upscale::method::off ) ) {
                upscale_history_.presented( *world.upscale_view, *world.upscale_input );
            } else {
                upscale_history_.clear();
            }
            if( slot.upscale_ready ) {
                if( reported_upscaler_ != world.upscale_view->effect ) {
                    reported_upscaler_ = world.upscale_view->effect;
                    upscale_submissions_ = 0;
                }
                ++upscale_submissions_;
                if( upscale_submissions_ == 1 || upscale_submissions_ == 8 ) {
                    const char *label = reported_upscaler_ == fp3d_upscale::method::fsr2 ?
                                        "FSR 2" : "FSR 3.1";
                    DebugLog( D_INFO, D_MAIN ) << "fp3d: " << label << " upscaled frame " <<
                        upscale_submissions_ << " (" << world.width << "x" << world.height << " -> " <<
                        world.upscale_view->display.width << "x" << world.upscale_view->display.height << ")";
                }
            }
            if( stage_trace ) {
                if( iris_drawn && stage_trace->save( submitted, trace_request_->prefix ) ) {
                    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER,
                                 "Iris city trace saved: %s (frame %d, history %d, time %d, sun %f,%f,%f)",
                                 trace_request_->prefix.c_str(), iris_frame->frame_counter,
                                 retain_render_history, source->clock.world_time, iris_frame->sun_direction[0],
                                 iris_frame->sun_direction[1], iris_frame->sun_direction[2] );
                } else {
                    SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris city QA capture failed: stage trace" );
                }
                trace_request_.reset();
            }
            if( iris_drawn && compiled && iris_post_ready &&
                SDL_getenv( "CDDA_IRIS_MATERIAL_AUDIT" ) &&
                SDL_GetTicks() >= iris_material_audit_after_ ) {
                iris_material_audit_after_ = SDL_GetTicks() + 3000;
                using C = fp3d_iris::material_class;
                using R = fp3d_iris::material_route;
                std::array<std::array<std::uint64_t, static_cast<size_t>( R::count )>,
                           static_cast<size_t>( C::count )> counts{};
                for( size_t i = 0; i < world.batches.size(); ++i ) {
                    const auto &draw = world.batches[i];
                    if( !shore_geometry_visible( draw.shore, iris_water ) ) { continue; }
                    const bool opaque = i < world.opaque_batches;
                    const auto material = classify_iris_material( draw, opaque );
                    const auto route = resolve_iris_route( draw, opaque, &iris_post_, iris_water,
                                       iris_weather, iris_water && world.has_iris_glass );
                    counts[static_cast<size_t>( material )][static_cast<size_t>( route )] += draw.instance_count;
                }
                for( size_t i = 0; i < counts.size(); ++i ) {
                    const auto &c = counts[i];
                    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER,
                                 "Iris material %s: pack opaque=%llu water=%llu weather=%llu native fallback=%llu emissive=%llu UI=%llu",
                                 fp3d_iris::material_class_name( static_cast<C>( i ) ).data(),
                                 static_cast<unsigned long long>( c[0] ),
                                 static_cast<unsigned long long>( c[1] ), static_cast<unsigned long long>( c[2] ),
                                 static_cast<unsigned long long>( c[3] ), static_cast<unsigned long long>( c[4] ),
                                 static_cast<unsigned long long>( c[5] ) );
                }
            }
            if( compiled && iris_post_ready ) {
                fp3d_shaderpacks::report_iris_gpu_frame( compiled->revision, iris_drawn, iris_post_error_ );
                if( repeated_iris_error ) {
                    fp3d_shaderpacks::request_ordinary_iris_after_dh_failure( compiled->revision, iris_post_error_ );
                }
            }
            if( iris_drawn && compiled && world.vrm_player_position ) {
                const auto stamp = player_.frame_stamp();
                const auto route = std::make_tuple( compiled->revision, stamp.instance, player_iris_passes );
                if( route != iris_player_route_ ) {
                    iris_player_route_ = route;
                    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER,
                                 "fp3d: Iris VRM submitted (instance=%llu, pose=%llu, entity=%d, shadow=%d, "
                                 "visible=%d, light=%u, material=%d, opaque=%u, blended=%u, native_sun=%d)",
                                 static_cast<unsigned long long>( stamp.instance ),
                                 static_cast<unsigned long long>( stamp.poses ), !!( player_iris_passes & 1 ),
                                 !!( player_iris_passes & 2 ), world.vrm_player_visible, world.vrm_player_light & 255u,
                                 world.vrm_player_material, static_cast<unsigned>( player_draws.size() ),
                                 static_cast<unsigned>( player_blended_draws.size() ), maps.sun != nullptr );
                }
            }
            slot.world_hand = drew_hands || world.hide_hand;
            slot.iris_hand = iris_drawn && hand_bound;
            if( !iris_drawn ) {
                slot.iris_post.depth_history = {};
                slot.iris_post.uniform_time.reset();
            }
            if( iris_drawn && iris_frame ) {
                slot.iris_avatar_bounds = avatar_bounds;
                slot.iris_actor_bounds = world.iris_actor_bounds;
                slot.iris_actor_count = iris_external_upscale ? 0 : world.iris_actor_count;
                iris_history_.presented( *iris_frame );
                if( sample_iris_water ) {
                    unsigned weather_quads = 0;
                    for( const auto &draw : world.batches ) {
                        if( draw.iris_weather ) {
                            weather_quads += draw.index_count / 6;
                        }
                    }
                    if( sample_water_depth && iris_water_instances ) {
                        fp3d_regression::iris_water_qa_save_depth( device_, submitted, water_depth_readback.get(),
                                world.width, world.height );
                    }
                    fp3d_regression::iris_water_qa_submitted( source->scene, iris_frame->current.eye_in_water,
                            iris_water_instances, source->camera.eye.height, world.overhead,
                            weather_quads, iris_weather );
                }
            } else {
                iris_history_.reset();
                slot.iris_post.uniform_time.reset();
            }
            if( !iris_drawn && !iris_selected ) {
                fp3d_regression::iris_water_qa_native_submitted( world.overhead );
            }
            if( queue_auxiliary ) {
                auxiliary_readback_.submitted( world.material_revision, auxiliary_slots );
            }
            if( fp3d_regression::sampling_gpu_buffers() ) {
                std::uint64_t slot_capacity = 0;
                for( const auto &frame : slots_ ) {
                    slot_capacity += frame.mesh.buffer_capacity() +
                                     std::uint64_t( frame.instances.capacity() ) + frame.commands.capacity() +
                                     frame.iris_post.replay_buffers.capacity();
                }
                fp3d_regression::gpu_buffer_frame metrics;
                metrics.mesh_stage_cpu_ms = ( stage_end - stage_begin ) / 1e6;
                metrics.copy_record_cpu_ms = ( copy_end - copy_begin ) / 1e6;
                metrics.resident_upload_bytes = update_resident ? resident_mesh_.delta_bytes() : 0;
                metrics.dynamic_upload_bytes = has_dynamic ? slot.mesh.delta_bytes() : 0;
                metrics.instance_upload_bytes = dynamic_instances ? slot.instances.delta_bytes() : 0;
                metrics.resident_instance_upload_bytes = static_instances ? resident_instances_.delta_bytes() : 0;
                if( static_instances ) {
                    metrics.resident_page_upload_bytes = resident_instances_.delta_prefix_upload_bytes();
                    metrics.resident_instance_merged_gap_bytes = resident_instances_.delta_merged_gap_bytes();
                    metrics.resident_packed_instances = static_cast<unsigned>( world.resident_instances.size() );
                }
                metrics.command_upload_bytes = slot.commands.delta_bytes();
                metrics.upload_copies = static_cast<unsigned>(
                                            ( update_resident ? resident_mesh_.delta_copy_count() : 0 ) +
                                            ( has_dynamic ? slot.mesh.delta_copy_count() : 0 ) +
                                            ( dynamic_instances ? slot.instances.delta_copy_count() : 0 ) +
                                            ( static_instances ? resident_instances_.delta_copy_count() : 0 ) +
                                            slot.commands.delta_copy_count() );
                metrics.resident_buffer_capacity = resident_mesh_.buffer_capacity();
                metrics.resident_instance_capacity = resident_instances_.capacity();
                metrics.frame_slot_buffer_capacity = slot_capacity;
                metrics.instances = static_cast<unsigned>( world.instances.size() + world.resident_instance_count );
                metrics.indirect_commands = static_cast<unsigned>( world.batches.size() );
                for( size_t i = 0; i < iris_pbr_atlases_.size(); ++i ) {
                    if( iris_pbr_images[i].texture ) {
                        metrics.pbr_upload_bytes += iris_pbr_atlases_[i].upload_bytes();
                    }
                }
                metrics.compute_batches = compute_ready ? static_cast<unsigned>( compute.indices.size() ) : 0;
                metrics.compute_upload_bytes = compute_uploaded ? terrain_compute_.upload_bytes() : 0;
                metrics.compute_input_reused = compute_ready && terrain_compute_.reuses_gpu_inputs();
                metrics.compute_dispatch_reused = compute_ready && terrain_compute_.reuses_dispatch();
                if( gpu_lights_uploaded ) {
                    metrics.light_compute_upload_bytes = resident_light_compute_.upload_bytes();
                    metrics.upload_copies += resident_light_compute_.upload_copies();
                    metrics.light_dispatch_reused = gpu_lights_reused;
                    if( gpu_lights_ready && !gpu_lights_reused ) {
                        metrics.light_compute_groups = resident_light_compute_.group_count();
                    }
                }
                for( size_t i = 0; i < terrain_lights.size(); ++i ) {
                    if( terrain_lights[i] && !( i == 1 && gpu_lights_ready ) ) {
                        metrics.light_vertex_upload_bytes += slot.terrain_lights[i].delta_bytes();
                        metrics.upload_copies += slot.terrain_lights[i].delta_copy_count();
                    }
                }
                metrics.occlusion_candidates = filtered ? occlusion_.candidate_count() : 0;
                metrics.camera_visible_chunks = world.camera_visible_chunks;
                metrics.camera_occluded_chunks = world.camera_occluded_chunks;
                metrics.model_cache_hits = world.model_cache_hits;
                metrics.model_cache_misses = world.model_cache_misses;
                metrics.static_draw_hits = world.static_draw_hits;
                metrics.static_draw_builds = world.static_draw_builds;
                metrics.direct_draw_calls = draws.direct_calls;
                metrics.indirect_draw_calls = draws.indirect_calls;
                metrics.recorded_indirect_commands = draws.indirect_commands;
                fp3d_regression::sample_gpu_buffers( metrics );
            }
            if( has_dynamic ) {
                slot.mesh.commit();
            }
            if( update_resident ) {
                resident_mesh_.commit();
                resident_source_ = world.resident_geometry;
            }
            if( dynamic_instances ) {
                slot.instances.commit_delta();
            }
            if( static_instances ) {
                resident_instances_.commit_delta();
            }
            slot.commands.commit_delta();
            for( size_t i = 0; i < terrain_lights.size(); ++i ) {
                if( terrain_lights[i] && !( i == 1 && gpu_lights_ready ) ) {
                    slot.terrain_lights[i].commit_delta();
                }
            }
            if( gpu_lights_ready ) {
                resident_light_compute_.commit();
                if( gpu_lights_reused ) {
                    fp3d_regression::turn_probe reused( "iris_resident_light_reused" );
                }
                if( !resident_light_logged_ ) {
                    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris resident instance lights: GPU compute active" );
                    resident_light_logged_ = true;
                }
            } else if( resident_instances_changed ) {
                resident_light_compute_.invalidate_output();
            }
            for( size_t i = 0; i < iris_pbr_atlases_.size(); ++i ) {
                if( iris_pbr_images[i].texture ) {
                    iris_pbr_atlases_[i].submitted();
                }
            }
            if( iris_frustum_uploaded ) { iris_frustum_.commit(); }
            if( iris_camera_commands && !iris_frustum_logged_ ) {
                SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris resident terrain: GPU frustum active" );
                iris_frustum_logged_ = true;
            }
            if( compute_uploaded ) { terrain_compute_.commit_uploads(); }
            if( compute_ready ) { terrain_compute_.commit_dispatch(); }
            if( !visible_ ) {
                DebugLog( D_INFO, D_MAIN ) << "fp3d: SDL GPU world submitted";
            }
            current_ = next;
            horizons_draws_ = world.horizons;
            if( compiled ) {
                const bool submitted_dh = iris_drawn && iris_dh;
                fp3d_shaderpacks::report_dh_frame( compiled->revision,
                                                  submitted_dh ? dh_draws : std::array<unsigned, 3>{},
                                                  submitted_dh && dh_depth_recorded,
                                                  submitted_dh && dh_depth_sampled );
            }
            visible_ = true;
            preparation_.submitted();
            return result::submitted;
        }

    private:
        const scene_pipelines *iris_overlay_pipelines( SDL_GPUTextureFormat format ) {
            if( format == fp3d_gpu::scene_target::color_format() ) {
                return &pipelines_;
            }
            const auto found = iris_overlays_.find( format );
            if( found != iris_overlays_.end() ) {
                return found->second.get();
            }
            auto pipelines = std::make_unique<scene_pipelines>();
            auto *vs = shader( device_, fp3d_gpu_shader_bytes::base_vertex,
                               sizeof( fp3d_gpu_shader_bytes::base_vertex ), true, 1, 0 );
            auto *fs = shader( device_, fp3d_gpu_shader_bytes::base_fragment,
                               sizeof( fp3d_gpu_shader_bytes::base_fragment ), false, 1, 6 );
            const bool ready = initialize_scene_pipelines( *pipelines, device_, vs, fs, format );
            for( auto *stage : { vs, fs } ) {
                if( stage ) {
                    SDL_ReleaseGPUShader( device_, stage );
                }
            }
            if( !ready ) {
                return nullptr;
            }
            return iris_overlays_.emplace( format, std::move( pipelines ) ).first->second.get();
        }

        bool initialize_projectiles() {
            if( !projectiles_attempted_ ) {
                projectiles_attempted_ = true;
                auto *vs = shader( device_, fp3d_gpu_shader_bytes::projectile_vertex,
                                   sizeof( fp3d_gpu_shader_bytes::projectile_vertex ), true, 1, 0 );
                auto *fs = shader( device_, fp3d_gpu_shader_bytes::projectile_fragment,
                                   sizeof( fp3d_gpu_shader_bytes::projectile_fragment ), false, 0, 1 );
                projectiles_ready_ = projectiles_.initialize( device_, vs, fs );
                for( auto *stage : { vs, fs } ) {
                    if( stage ) {
                        SDL_ReleaseGPUShader( device_, stage );
                    }
                }
            }
            return projectiles_ready_;
        }

        SDL_GPUTexture *shadow_texture( SDL_GPUTexture *&texture, bool &attempted, Uint32 width,
                                        Uint32 height = 0 ) {
            if( attempted ) {
                return texture;
            }
            attempted = true;
            SDL_GPUTextureCreateInfo info{};
            info.type = SDL_GPU_TEXTURETYPE_2D;
            info.format = fp3d_gpu::scene_target::depth_format();
            info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
            info.width = width;
            info.height = height ? height : width;
            info.layer_count_or_depth = 1;
            info.num_levels = 1;
            if( SDL_GPUTextureSupportsFormat( device_, info.format, info.type, info.usage ) &&
                initialize_shadow_caster() ) {
                texture = SDL_CreateGPUTexture( device_, &info );
            }
            if( !texture ) {
                DebugLog( D_WARNING, D_MAIN ) << "fp3d: SDL GPU shadow map unavailable at "
                                             << info.width << "x" << info.height;
            }
            return texture;
        }

        bool initialize_shadow_caster() {
            if( shadow_caster_ready_ ) {
                return true;
            }
            auto *vs = shader( device_, fp3d_gpu_shader_bytes::base_vertex,
                               sizeof( fp3d_gpu_shader_bytes::base_vertex ), true, 1, 0 );
            auto *fs = shader( device_, fp3d_gpu_shader_bytes::shadow_caster_fragment,
                               sizeof( fp3d_gpu_shader_bytes::shadow_caster_fragment ), false, 0, 1 );
            shadow_caster_ready_ = shadow_caster_.initialize( device_, vs, fs,
                                   fp3d_gpu::mesh_pass::shadow_caster );
            if( vs ) {
                SDL_ReleaseGPUShader( device_, vs );
            }
            if( fs ) {
                SDL_ReleaseGPUShader( device_, fs );
            }
            return shadow_caster_ready_;
        }

        bool initialize_pipelines() {
            if( pipelines_ready_ ) {
                return true;
            }
            auto *vs = shader( device_, fp3d_gpu_shader_bytes::base_vertex,
                               sizeof( fp3d_gpu_shader_bytes::base_vertex ), true, 1, 0 );
            auto *fs = shader( device_, fp3d_gpu_shader_bytes::base_fragment,
                               sizeof( fp3d_gpu_shader_bytes::base_fragment ), false, 1, 6 );
            auto *sky_vs = shader( device_, fp3d_gpu_shader_bytes::sky_vertex,
                                   sizeof( fp3d_gpu_shader_bytes::sky_vertex ), true, 1, 0 );
            auto *sky_fs = shader( device_, fp3d_gpu_shader_bytes::sky_fragment,
                                   sizeof( fp3d_gpu_shader_bytes::sky_fragment ), false, 1, 0 );
            pipelines_ready_ = initialize_scene_pipelines( pipelines_, device_, vs, fs ) &&
                               sky_.initialize( device_, sky_vs, sky_fs ) &&
                               unknown_background_.initialize( device_, vs, fs,
                                       fp3d_gpu::mesh_pass::unknown_background );
            for( auto *stage : { vs, fs, sky_vs, sky_fs } ) {
                if( stage ) {
                    SDL_ReleaseGPUShader( device_, stage );
                }
            }
            return pipelines_ready_;
        }

        struct frame_slot {
            fp3d_gpu::scene_target target;
            std::unique_ptr<fp3d_upscale::gpu_inputs> upscale;
            std::unique_ptr<fp3d_upscale::presentation_storage> generated;
            bool upscale_ready = false;
            std::unique_ptr<fp3d_iris::pack_graph_images> iris_images;
            fp3d_iris::scene_post::frame_slot iris_post;
            std::array<float, 4> iris_avatar_bounds{ 1.f, 1.f, 0.f, 0.f };
            iris_actor_rects iris_actor_bounds{};
            size_t iris_actor_count = 0;
            fp3d_gpu::indexed_mesh mesh;
            fp3d_gpu::upload_buffer instances;
            fp3d_gpu::upload_buffer commands;
            std::array<fp3d_gpu::upload_buffer, 2> terrain_lights;
            std::vector<SDL_GPUIndexedIndirectDrawCommand> retained_draws;
            bool world_hand = false;
            bool iris_hand = false;
            Uint32 width = 0;
            Uint32 height = 0;
        };

        std::optional<fp3d_upscale::frame> record_temporal_inputs( SDL_GPUCommandBuffer *command,
                frame_slot &slot, const prepared_world &world, SDL_GPUTexture *depth ) {
            const auto &view = *world.upscale_view;
            const auto &input = *world.upscale_input;
            if( !depth || ( depth == slot.target.depth() && !slot.target.sampleable_depth() ) ) {
                SDL_SetError( "Experimental FSR requires a sampleable depth buffer" );
                return std::nullopt;
            }
            if( !slot.upscale ) {
                slot.upscale = std::make_unique<fp3d_upscale::gpu_inputs>( renderer_ );
            }
            const auto &previous_slot = slots_[current_];
            if( !slot.upscale->allocate( world.width, world.height, view.display.width,
                                        view.display.height, view.effect != fp3d_upscale::method::off ) ||
                !slot.upscale->record_static_motion( command, depth, slot.target.native_color(),
                                                     previous_slot.target.native_color(), input.reproject,
                                                     input.jitter, input.previous_jitter, input.reset ) ) {
                return std::nullopt;
            }
            constexpr float radians = .01745329252f;
            const float vfov = 2.f * std::atan( std::tan( fp3d_camera::horizontal_fov_degrees * .5f * radians ) *
                                               world.height / world.width );
            return fp3d_upscale::frame{ device_, command, slot.target.native_color(), depth, slot.upscale->motion(), slot.upscale->reactive(), slot.upscale->output(),
                world.width, world.height, view.display.width, view.display.height,
                input.jitter[0], input.jitter[1], fp3d_camera::near_clip, world.far_clip,
                vfov, input.frame_ms, input.reset
            };
        }

        bool record_framegen( const fp3d_upscale::frame &frame_in, frame_slot &slot,
                              const iris_frame_source &source ) {
            auto frame = frame_in;
            const bool qa = SDL_getenv( "CDDA_FP3D_FRAMEGEN_QA" ) != nullptr;
            if( frame.frame_ms > 25.f || frame.frame_ms < 4.f ) {
                if( !qa ) {
                    upscale_backend_.invalidate_generation();
                    return false;
                }
                // Exercise the GPU/SDL presentation in an isolated test even if
                // capture or driver checks make the base frames arrive late.
                frame.frame_ms = 16.67f;
            }
            if( !slot.generated ) {
                slot.generated = std::make_unique<fp3d_upscale::presentation_storage>( renderer_ );
            }
            if( !slot.generated->allocate( frame.output_width, frame.output_height ) ) {
                upscale_backend_.invalidate_generation();
                return false;
            }
            constexpr float radians = .01745329252f;
            const auto &camera = source.camera;
            const float yaw = camera.yaw * radians;
            const float pitch = camera.pitch * radians;
            const float sy = std::sin( yaw );
            const float cy = std::cos( yaw );
            const float sp = std::sin( pitch );
            const float cp = std::cos( pitch );
            const auto &origin = source.scene.origin;
            const fp3d_upscale::framegen_camera basis{
                { origin.x() + camera.eye.x, origin.z() * fp3d_camera::floor_height + camera.eye.height,
                  origin.y() + camera.eye.y },
                { sp * sy, cp, -sp * cy },
                { cy, 0.f, sy },
                { cp * sy, -sp, -cp * cy }
            };
            const auto result = upscale_backend_.generate( frame, slot.upscale_ready ?
                                slot.upscale->output() : slot.target.native_color(),
                                slot.generated->native(), basis );
            if( result == fp3d_upscale::generation_result::failed ) {
                framegen_failed_ = true;
                SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: FSR frame generation fell back: %s",
                             SDL_GetError() );
            }
            return result == fp3d_upscale::generation_result::generated &&
                   fp3d_upscale::frame_feeds_generation( frame.frame_ms, frame.reset );
        }

        SDL_Renderer *renderer_;
        SDL_GPUDevice *device_;
        fp3d_player_model::player_renderer player_;
        fp3d_upscale::history upscale_history_;
        bool upscale_failed_ = false;
        fp3d_upscale::method upscale_selected_ = fp3d_upscale::method::off;
        fp3d_upscale::method reported_upscaler_ = fp3d_upscale::method::off;
        unsigned upscale_submissions_ = 0;
        fp3d_upscale::backend upscale_backend_;
        fp3d_upscale::framegen_present_order framegen_order_;
        bool framegen_failed_ = false;
        bool showing_generated_ = false;
        unsigned framegen_presentations_ = 0;
        std::string iris_error_;
        std::string iris_post_error_;
        bool iris_player_geometry_warned_ = false;
        std::optional<std::tuple<std::uint64_t, std::uint64_t, std::uint8_t>> iris_player_route_;
        Uint64 iris_material_audit_after_ = 0;
        struct iris_trace_request {
            std::string prefix;
            float yaw;
            float pitch;
        };
        std::optional<iris_trace_request> trace_request_;
        fp3d_iris::scene_post iris_post_;
        iris_draw_route_cache iris_draw_routes_;
        bool iris_draw_route_cache_enabled_ = !SDL_getenv( "CDDA_FP3D_QA_DISABLE_IRIS_ROUTE_CACHE" );
        bool iris_material_lookup_cache_enabled_ = !SDL_getenv( "CDDA_FP3D_QA_DISABLE_MATERIAL_LOOKUP_CACHE" ) &&
                iris_draw_route_cache_enabled_;
        std::optional<std::uint64_t> iris_render_material_revision_;
        std::optional<fp3d_iris::material_id_map> iris_render_block_materials_;
        int iris_render_shadow_water_ = -1;
        fp3d_iris::frame_history iris_history_;
        fp3d_iris::resident_light_compute resident_light_compute_;
        bool resident_light_logged_ = false;
        std::array<frame_slot, 2> slots_;
        fp3d_gpu::indexed_mesh resident_mesh_;
        fp3d_gpu::upload_buffer resident_instances_;
        std::shared_ptr<const fp3d_geometry::mesh> resident_source_;
        scene_pipelines pipelines_;
        fp3d_gpu::sky_pipeline sky_;
        fp3d_gpu::textured_pipeline unknown_background_;
        std::map<SDL_GPUTextureFormat, fp3d_gpu::textured_pipeline> behind_water_;
        std::map<SDL_GPUTextureFormat, fp3d_gpu::textured_pipeline> opaque_replays_;
        std::map<SDL_GPUTextureFormat, std::unique_ptr<scene_pipelines>> iris_overlays_;
        fp3d_gpu::projectile_pipeline projectiles_;
        bool projectiles_attempted_ = false;
        bool projectiles_ready_ = false;
        SDL_GPUTexture *filtered_atlas_ = nullptr;
        unsigned atlas_revision_ = 0;
        size_t atlas_slots_ = 0;
        std::array<fp3d_gpu::pbr_atlas, 2> iris_pbr_atlases_{
            fp3d_gpu::pbr_atlas( fp3d_gpu::pbr_atlas::encoding::lab_normals ),
            fp3d_gpu::pbr_atlas( fp3d_gpu::pbr_atlas::encoding::lab_specular )
        };
        fp3d_gpu::auxiliary_readback auxiliary_readback_;
        terrain_compute_pass terrain_compute_;
        iris_frustum_pass iris_frustum_;
        occlusion_pass occlusion_;
        bool iris_frustum_enabled_ = false;
        bool iris_frustum_logged_ = false;
        bool terrain_compute_enabled_ = false;
        bool occlusion_enabled_ = false;
        fp3d_gpu::textured_pipeline shadow_caster_;
        fp3d_gpu::shadow_maps shadow_maps_;
        bool beam_attempted_ = false;
        bool sun_attempted_ = false;
        bool far_sun_attempted_ = false;
        bool point_attempted_ = false;
        bool shadow_caster_ready_ = false;
        SDL_GPUFence *fence_ = nullptr;
        mutable fp3d_gpu::submission_completion completion_;
        mutable fp3d_regression::gpu_queries timestamps_;
        fp3d_gpu::frame_preparation preparation_;
        unsigned current_ = 0;
        prepared_world::horizons_draws horizons_draws_{};
        bool visible_ = false;
        bool pipelines_ready_ = false;
        bool failed_ = false;
};

// Called ONLY after the normal window SDL_RenderPresent has submitted the
// SDL atlas writes. SDL_FlushRenderer alone is insufficient on GPU backend.
inline bool render_after_present( SDL_Renderer *renderer, const prepared_world &world,
                                  const char *path,
                                  std::unique_ptr<fp3d_gpu::scene_target> *preview = nullptr )
{
    auto *device = SDL_GetGPURendererDevice( renderer );
    if( !device || !( SDL_GetGPUShaderFormats( device ) & SDL_GPU_SHADERFORMAT_DXBC ) ||
        world.material_revision != fp3d_materials::revision() ) {
        return SDL_SetError( "FP3D QA device or atlas revision mismatch" );
    }
    auto *atlas = fp3d_gpu::native_atlas( renderer, fp3d_materials::gpu_colour_atlas( renderer ) );
    if( !atlas ) return false;
    const Uint32 width = world.width;
    const Uint32 height = world.height;
    // D3D12 buffer-to-texture copies require a 256-byte row pitch.
    const Uint32 row_pixels = ( width + 63 ) & ~Uint32( 63 );
    resources r( device );
    if( !r.target->initialize( renderer, width, height ) ) return false;
    r.vs = shader( device, fp3d_gpu_shader_bytes::base_vertex,
                   sizeof( fp3d_gpu_shader_bytes::base_vertex ), true, 1, 0 );
    r.fs = shader( device, fp3d_gpu_shader_bytes::base_fragment,
                   sizeof( fp3d_gpu_shader_bytes::base_fragment ), false, 1, 6 );
    if( !initialize_scene_pipelines( r.pipelines, device, r.vs, r.fs ) ||
        !r.mesh.initialize( device, world.geometry ) ) return false;
    if( !stage_instances( device, world.instances, r.instances, false ) ||
        !stage_draws( device, world, r.draw_commands ) ) {
        return false;
    }
    const auto instance_bytes = world.instances.size() * sizeof( fp3d_gpu::mesh_instance );
    SDL_GPUTransferBufferCreateInfo staging{};
    staging.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    staging.size = row_pixels * height * 4;
    r.readback = SDL_CreateGPUTransferBuffer( device, &staging );
    if( !r.readback ) return false;
    auto *cmd = SDL_AcquireGPUCommandBuffer( device );
    if( !cmd ) return false;
    auto *copy = SDL_BeginGPUCopyPass( cmd );
    if( !copy ) { SDL_CancelGPUCommandBuffer( cmd ); return false; }
    const bool uploaded = r.mesh.record( copy ) && r.instances.record( copy ) &&
                          r.draw_commands.record( copy );
    SDL_EndGPUCopyPass( copy );
    if( !uploaded ) { SDL_CancelGPUCommandBuffer( cmd ); return false; }
    if( !record_world( cmd, *r.target, world, atlas, r.pipelines,
                       world_meshes{ r.mesh }, r.instances.get(), r.draw_commands.get() ) ) {
        SDL_CancelGPUCommandBuffer( cmd );
        return false;
    }
    const unsigned indirect_calls = ( world.opaque_batches > 0 ) +
                                    ( world.badge_end > world.opaque_batches ) +
                                    ( world.blend_end > world.badge_end ) +
                                    ( world.batches.size() > world.blend_end );
    copy = SDL_BeginGPUCopyPass( cmd );
    if( !copy ) { SDL_CancelGPUCommandBuffer( cmd ); return false; }
    SDL_GPUTextureRegion src{};
    src.texture = r.target->native_color();
    src.w = width;
    src.h = height;
    src.d = 1;
    SDL_GPUTextureTransferInfo dst{};
    dst.transfer_buffer = r.readback;
    dst.pixels_per_row = row_pixels;
    dst.rows_per_layer = height;
    SDL_DownloadFromGPUTexture( copy, &src, &dst );
    SDL_EndGPUCopyPass( copy );
    r.fence = SDL_SubmitGPUCommandBufferAndAcquireFence( cmd );
    if( !r.fence || !SDL_WaitForGPUFences( device, true, &r.fence, 1 ) ) return false;
    void *pixels = SDL_MapGPUTransferBuffer( device, r.readback, false );
    if( !pixels ) return false;
    // Explicit QA check: reject a blank clear-only frame before saving.
    const auto *rgba = static_cast<const Uint8 *>( pixels );
    unsigned changed = 0;
    for( Uint32 y = 0; y < height; ++y ) {
        for( Uint32 x = 0; x < width; ++x ) {
            const Uint32 i = 4 * ( y * row_pixels + x );
            if( rgba[i] != 10 || rgba[i + 1] != 13 || rgba[i + 2] != 15 ) {
                ++changed;
            }
        }
    }
    std::unique_ptr<SDL_Surface, decltype( &SDL_DestroySurface )> image(
        SDL_CreateSurfaceFrom( width, height, SDL_PIXELFORMAT_RGBA32, pixels, row_pixels * 4 ),
        SDL_DestroySurface );
    const bool saved = image && changed > 100 && changed < width * height &&
                       SDL_SaveBMP( image.get(), path );
    image.reset();
    SDL_UnmapGPUTransferBuffer( device, r.readback );
    DebugLog( D_INFO, D_MAIN ) << "fp3d: GPU_WORLD_QA saved=" << saved
                              << ", floors=" << world.floor_count
                              << ", walls=" << world.wall_count
                              << ", uncapped_walls=" << world.uncapped_walls
                              << ", batches=" << world.batches.size()
                              << ", indirect_calls=" << indirect_calls
                              << ", ramps=" << world.ramp_count
                              << ", doors=" << world.door_count
                              << ", windows=" << world.window_count
                              << ", plants=" << world.plant_count
                              << ", stairs=" << world.stair_count
                              << ", furniture=" << world.furniture_count
                              << ", wheels=" << world.vehicle_geometry.wheels
                              << ", modular_parts=" << world.vehicle_geometry.modular_parts
                              << ", connected_shells=" << world.vehicle_geometry.connected_shells
                              << ", sprites=" << world.sprite_count
                              << ", badges=" << world.badge_count
                              << ", panes=" << world.pane_count
                              << ", vehicle_panes=" << world.vehicle_pane_count
                              << ", ground_layers=" << world.ground_layer_count
                              << ", animated_fields=" << world.animated_field_count
                              << ", missing=" << world.missing
                              << ", vertices=" << world.geometry.vertices.size()
                              << ", indices=" << world.geometry.indices.size()
                              << ", instances=" << world.instances.size()
                              << ", instance_bytes=" << instance_bytes
                              << ", overhead=" << world.overhead
                              << ", nonclear_pixels=" << changed;
    if( saved && preview ) {
        *preview = std::move( r.target );
    }
    return saved;
}
} // namespace fp3d_gpu_world_qa
#endif
