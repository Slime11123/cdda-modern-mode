#include "fp3d_fling.h"
#include "fp3d_peer_scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <limits>
#include <memory>
#include <unordered_map>
#include <utility>

#include <climits>
#include "cata_tiles.h"
#include "fp3d_creature_icons.h"
#include "fp3d_scene.h"
#include "field_type.h"
#include "fp3d_iris_block_light.h"
#include "fp3d_peer_view.h"
#include "fp3d_pit.h"
#include "fp3d_snapshot.h"
#include "fp3d_sprite_geometry.h"
#include "fp3d_evolution.h"
#include "fp3d_zombie_speed.h"
#include "veh_type.h"
#include "mapdata.h"
#include "options.h"
#include "tile_variation.h"
#include "weather_type.h"

namespace fp3d_multiplayer
{
namespace
{
using namespace fp3d_snapshot;

tripoint_abs_ms tile_of( const peer_pose &pose )
{
    return tripoint_abs_ms( static_cast<int>( std::floor( pose.x ) ),
                            static_cast<int>( std::floor( pose.y ) ), pose.z );
}

bool update_chassis( fp3d_vehicle::vehicle_view &car, const peer_view &view )
{
    const auto it = view.visual_chassis.find( car.render_identity );
    if( it == view.visual_chassis.end() ) {
        return false;
    }
    const auto &pose = it->second;
    const std::array<float, 2> offset{ static_cast<float>( pose.x - car.origin.x() - .5 ),
                                       static_cast<float>( pose.y - car.origin.y() - .5 ) };
    const float heading = static_cast<float>( pose.heading );
    if( car.angle_degrees == heading && car.root_offset == offset ) {
        return false;
    }
    car.continuous = true;
    car.root_offset = offset;
    car.angle_degrees = heading;
    return true;
}

void place_actor( sprite &image, const peer_pose &pose )
{
    image.position = tile_of( pose );
    image.creature_entity_id = pose.id;
    image.mirrored = pose.left;
    image.realtime_offset = std::array<float, 2>{
        static_cast<float>( pose.x - image.position.x() - 0.5 ),
        static_cast<float>( pose.y - image.position.y() - 0.5 )
    };
}

// A cached scene may receive a new pose or lose an effect between terrain snapshots.
bool update_actor_pose( sprite &image, const peer_pose &pose,
                        const std::vector<std::string> *actor_effects = nullptr )
{
    const auto *effects = actor_effects ? actor_effects : pose.outfit ? &pose.outfit->badges : nullptr;
    const bool character = image.kind == sprite_kind::character;
    bool changed = false;
    if( character ) {
        const bool walking = !( pose.flags & ( fp3d_fling::mask | peer_pose::passenger | peer_pose::driving |
                                              peer_pose::sleeping | peer_pose::dead | peer_pose::swimming |
                                              peer_pose::prone ) );
        const float height = player_sprite_height( pose.flags );
        changed = image.height != height || image.walk_eligible != walking;
        image.height = height;
        image.walk_eligible = walking;
    }
    bool bleeding = false;
    size_t count = 0;
    const auto add = [&]( const std::string &id ) {
        if( count == image.status_icons.size() ) {
            image.status_icons.push_back( id );
            changed = true;
        } else if( image.status_icons[count] != id ) {
            image.status_icons[count] = id;
            changed = true;
        }
        ++count;
    };
    if( effects && !effects->empty() ) {
        const auto active = [&]( const std::string &id ) {
            return std::find( effects->begin(), effects->end(), id ) != effects->end();
        };
        bleeding = active( "bleed" );
        for( const auto &id : fp3d_creature_icons::priority ) {
            if( active( id ) ) {
                add( "overlay_effect_" + id );
            }
        }
        for( const auto &id : *effects ) {
            if( !fp3d_creature_icons::known( id ) ) {
                add( "overlay_effect_" + id );
            }
        }
    }
    const int stance = character ? pose.flags : 0;
    if( stance & peer_pose::prone ) {
        add( "overlay_prone" );
    } else if( stance & peer_pose::crouching ) {
        add( "overlay_crouch" );
    } else if( stance & peer_pose::running ) {
        add( "overlay_run" );
    }
    changed |= image.bleeding != bleeding || image.status_icons.size() != count;
    image.bleeding = bleeding;
    image.status_icons.resize( count );
    return changed;
}

void surface_effect( scene_snapshot &scene, cell &tile, const std::string &id, int intensity )
{
    const field_type_str_id type( id );
    if( !type.is_valid() || intensity <= 0 || intensity > type->get_max_intensity() ||
        !type->display_field || id == "fd_direction" ) {
        return;
    }
    const bool gas = type->phase == phase_id::GAS;
    if( !gas && type->phase != phase_id::PLASMA && id != "fd_fatigue" ) {
        tile.ground_fields.push_back( { id, intensity } );
        return;
    }
    auto &image = scene.sprites.emplace_back();
    image.kind = sprite_kind::field;
    image.position = tile.position;
    image.id = id;
    image.field_intensity = intensity;
    image.field_emissive = type->get_intensity_level( intensity - 1 ).light_emitted > 0.f;
    const bool cloud = gas && id != "fd_flame_burst" && id != "fd_fire_vent" && id != "fd_incendiary";
    image.height = ( cloud ? .95f : .75f ) + .15f * std::clamp( intensity, 1, 3 );
    image.elevation = fp3d_pit::surface_height( tile.terrain ) + ( cloud ? .45f : 0.f );
}
} // namespace

bool draw_creature_in_view( const peer_view &view, const creature_pose &actor, const peer_pose *eye )
{
    if( view.creature_sprite_visible( actor ) ) {
        return true;
    }
    if( !eye && !view.players.empty() ) {
        eye = &view.players.front();
    }
    // A rider can cross several cells between reliable terrain updates. Only a
    // newer, server-authorized sample on this floor can supersede the old mask.
    return eye && ( eye->flags & ( peer_pose::passenger | peer_pose::driving ) ) &&
           eye->z == view.terrain.z && actor.z == view.terrain.z && view.terrain.vehicle_tick &&
           std::max( view.creature_tick, actor.motion_tick ) > view.terrain.vehicle_tick;
}

bool update_peer_offsets( fp3d_snapshot::scene_snapshot &scene, const peer_view &view,
                          const std::vector<peer_pose> &display, bool *appearance_changed )
{
    // Keep geometry and occlusion fixed between authoritative samples.
    bool changed = false;
    // Private HUD updates can arrive between two pose samples. Reach is
    // only a fallback for peers that have not received an item icon yet.
    const auto &icon = view.hud.held_item_icon;
    const auto &held_id = icon.id.empty() ? view.reach_weapon : icon.id;
    const auto &sprite_id = held_id == "corpse" && !view.held_sprite.empty() ? view.held_sprite : held_id;
    if( display.empty() || ( display.front().flags & peer_pose::dead ) || held_id.empty() ) {
        changed = scene.held_item.has_value();
        scene.held_item.reset();
        scene.held_item_type.clear();
        scene.hud.held_two_handed.reset();
    } else if( !scene.held_item || scene.held_item_type != held_id || scene.held_item->id != sprite_id ||
               scene.held_item->variant != icon.variant ||
               scene.hud.held_two_handed != view.hud.held_two_handed ) {
        scene.held_item_type = held_id;
        scene.hud.held_two_handed = view.hud.held_two_handed;
        auto &held = scene.held_item.emplace();
        held.kind = fp3d_snapshot::sprite_kind::held_item;
        held.position = scene.origin;
        held.id = sprite_id;
        held.variant = icon.variant;
        changed = true;
    }
    if( appearance_changed ) {
        *appearance_changed = changed;
    }
    size_t moving = 0;
    for( const auto &pose : display ) {
        if( !pose.drag || pose.drag->tile.z() != view.terrain.z ) {
            continue;
        }
        const auto &p = pose.drag->tile;
        const auto cell = view.terrain.cells.find( { p.x(), p.y() } );
        if( cell == view.terrain.cells.end() || cell->second.remembered || cell->second.second.empty() ) {
            continue;
        }
        const auto next = pose.drag->at( pose.x, pose.y );
        if( moving == scene.dragged_furniture.size() ) {
            scene.dragged_furniture.push_back( next );
            changed = true;
        } else {
            auto &old = scene.dragged_furniture[moving];
            changed |= old.tile != next.tile || old.shift != next.shift;
            old = next;
        }
        ++moving;
    }
    changed |= moving != scene.dragged_furniture.size();
    scene.dragged_furniture.resize( moving );
    for( auto &car : scene.vehicles ) {
        changed |= update_chassis( car, view );
        if( scene.rider && !display.empty() && display.front().chassis == car.render_identity ) {
            auto &rider = *scene.rider;
            const double x = display.front().x - .5;
            const double y = display.front().y - .5;
            changed |= rider.world_x != x || rider.world_y != y || rider.vehicle_angle != car.angle_degrees;
            rider.world_x = x;
            rider.world_y = y;
            rider.vehicle_angle = car.angle_degrees;
        }
    }
    const double age = std::chrono::duration<double>( std::chrono::steady_clock::now() -
                       view.creature_time ).count();
    for( auto &image : scene.sprites ) {
        if( !image.creature_entity_id ) {
            continue;
        }
        const auto update = [&]( const peer_pose &pose, double x, double y,
                                 const std::vector<std::string> *effects = nullptr ) {
            if( image.kind == fp3d_snapshot::sprite_kind::character &&
                update_actor_pose( image, pose, effects ) ) {
                changed = true;
                if( appearance_changed ) {
                    *appearance_changed = true;
                }
            }
            // A reliable outfit can follow a motion sample in the same tick.
            // Refresh this actor without rebuilding terrain or resetting gait.
            if( image.kind == fp3d_snapshot::sprite_kind::character && pose.outfit ) {
                const auto &look = *pose.outfit;
                if( image.id != look.base || image.male != look.male || image.overlays != look.overlays ) {
                    image.id = look.base;
                    image.male = look.male;
                    image.overlays = look.overlays;
                    if( appearance_changed ) {
                        *appearance_changed = true;
                    }
                    changed = true;
                }
            }
            const std::array<float, 2> offset{
                static_cast<float>( x - image.position.x() - .5 ),
                static_cast<float>( y - image.position.y() - .5 )
            };
            if( image.realtime_offset != offset ) {
                image.realtime_offset = offset;
                if( image.is_avatar ) {
                    scene.player_offset = offset;
                }
                changed = true;
            }
        };
        const auto actor = view.creatures.find( image.creature_entity_id );
        if( actor != view.creatures.end() && actor->second.z == image.position.z() ) {
            const auto pos = view.creature_position( actor->second, age );
            update( actor->second, pos.first, pos.second, &actor->second.effects );
            continue;
        }
        for( const auto &pose : display ) {
            if( pose.id == image.creature_entity_id && pose.z == image.position.z() ) {
                // A fast pose can arrive between two reliable scene snapshots.
                const auto floor = view.terrain.cells.find( { image.position.x(), image.position.y() } );
                const float base = floor != view.terrain.cells.end() ?
                                   fp3d_pit::surface_height( floor->second.first ) : 0.f;
                const float elevation = base + fp3d_fling::clearance( fp3d_fling::lift( pose.flags ),
                                        floor != view.terrain.cells.end() && floor->second.covered );
                if( !pose.chassis && image.elevation != elevation ) {
                    image.elevation = elevation;
                    changed = true;
                }
                update( pose, pose.x, pose.y );
                break;
            }
        }
    }
    return changed;
}

float player_sprite_height( int posture )
{
    if( posture & ( peer_pose::sleeping | peer_pose::dead | peer_pose::prone ) ) {
        return .55f;
    }
    if( posture & peer_pose::swimming ) {
        return .9f;
    }
    return posture & peer_pose::crouching ? 1.2f : 1.8f;
}

std::vector<fp3d_iris::block_light_source> peer_sky_exposure(
    const fp3d_snapshot::scene_snapshot &scene )
{
    // Cutting the verified roof away must not let sunlight into the room.
    std::vector<fp3d_iris::block_light_source> exposed;
    for( const auto &tile : scene.cells ) {
        if( tile.known == fp3d_snapshot::knowledge::visible && !tile.exterior_only &&
            tile.position.z() >= 0 && !tile.ceiling_present && !tile.cutaway_ceiling ) {
            exposed.push_back( { tile.position, fp3d_iris::max_block_light } );
        }
    }
    return exposed;
}

struct peer_terrain_art {
    struct definition {
        fp3d_snapshot::cell base;
        int emission = 0;
    };
    std::unordered_map<std::string, definition> definitions;

    const definition &get( const std::string &id ) {
        using namespace fp3d_snapshot;
        const auto it = definitions.find( id );
        if( it != definitions.end() ) {
            return it->second;
        }
        // Only static terrain definitions can survive a delta. The caller
        // copies the result before the next lookup, including at capacity.
        if( definitions.size() >= 2048 ) {
            definitions.clear();
        }
        definition entry;
        {
            const ter_str_id terrain_id( id );
            if( terrain_id.is_valid() ) {
                cell &base = entry.base;
                entry.emission = terrain_id->light_emitted;
                base.terrain = id;
                base.kind = terrain_shape( base.terrain );
                base.water = terrain_water( *terrain_id );
                base.open_air = base.terrain == "t_open_air";
                base.floor_present = !terrain_id->has_flag( ter_furn_flag::TFLAG_NO_FLOOR ) &&
                                     !terrain_id->has_flag( ter_furn_flag::TFLAG_NO_FLOOR_WATER );
                base.goes_up = terrain_id->has_flag( ter_furn_flag::TFLAG_GOES_UP );
                base.goes_down = terrain_id->has_flag( ter_furn_flag::TFLAG_GOES_DOWN );
                base.vegetation_height = vegetation_height( base.terrain );
                if( base.vegetation_height > 0 ) {
                    base.vegetation = base.terrain;
                    base.kind = terrain_kind::floor;
                }
            }
        }
        return definitions.emplace( id, std::move( entry ) ).first->second;
    }
};

void prepare_peer_terrain( peer_map &terrain, const std::vector<std::pair<int, int>> &changes,
                           bool full ) noexcept
{
    try {
        if( full || !terrain.terrain_art ) {
            terrain.terrain_art = std::make_shared<peer_terrain_art>();
        }
        // Packet validation and commit have finished. Never speculate from
        // a local save or beyond the host's delivered visibility.
        auto &art = *terrain.terrain_art;
        size_t remaining = 96;
        if( full ) {
            for( const auto &tile : terrain.cells ) {
                art.get( tile.second.first );
                if( --remaining == 0 ) {
                    break;
                }
            }
        } else {
            for( const auto &pos : changes ) {
                const auto tile = terrain.cells.find( pos );
                if( tile != terrain.cells.end() ) {
                    art.get( tile->second.first );
                }
                if( --remaining == 0 ) {
                    break;
                }
            }
        }
    } catch( const std::exception & ) {
        terrain.terrain_art.reset();
    }
}

static void capture_peer_terrain( fp3d_snapshot::scene_snapshot &scene, const peer_map &terrain,
                                  bool overhead )
{
    using namespace fp3d_snapshot;
    peer_terrain_art fallback;
    auto &artwork = terrain.terrain_art ? *terrain.terrain_art : fallback;
    scene.cells.reserve( terrain.cells.size() + terrain.storeys.size() );
    for( const auto &[xy, source] : terrain.cells ) {
        const auto &definition = artwork.get( source.first );
        const auto &art = definition.base;
        if( art.terrain.empty() ) {
            continue;
        }
        auto &tile = scene.cells.emplace_back( art );
        tile.position = tripoint_abs_ms( xy.first, xy.second, terrain.z );
        if( source.stair_directions ) {
            tile.goes_up = ( source.stair_directions & 1 ) != 0;
            tile.goes_down = ( source.stair_directions & 2 ) != 0;
        }
        if( !source.second.empty() ) {
            tile.furniture = fp3d_furniture::describe( source.second );
            tile.furniture_turns = source.furniture_turns;
            const auto height = vegetation_height( source.second );
            if( height > 0 || source.second == "f_lilypad" ) {
                tile.vegetation = source.second;
                tile.vegetation_height = height;
            }
        }
        if( source.remembered ) {
            tile.known = knowledge::remembered;
            ++scene.remembered;
            continue;
        }
        ++scene.visible;
        // The host sends appliance parts with the visible grid, not with moving chassis.
        if( !tile.furniture && source.grid ) {
            for( const auto &entry : source.grid->parts ) {
                const vpart_id part( entry.first );
                if( part.is_valid() && part->has_flag( VPFLAG_APPLIANCE ) ) {
                    tile.furniture = fp3d_furniture::describe( part->looks_like );
                    if( tile.furniture ) {
                        tile.appliance = entry.first;
                    }
                    break;
                }
            }
        }
        tile.ceiling_present = source.covered && !overhead;
        tile.cutaway_ceiling = source.covered && overhead;
        if( !source.covered && scene.weather.particles != fp3d_weather::precipitation::none ) {
            scene.weather.columns.push_back( tile.position );
        }
        if( !source.item.empty() ) {
            auto &image = scene.sprites.emplace_back();
            image.position = tile.position;
            image.kind = sprite_kind::item;
            image.id = source.item;
            image.variant = source.visible_item_variant();
            image.height = .7f;
            image.multiple_items = source.pile.size() > 1;
            image.revivable = source.revivable;
            image.elevation = fp3d_pit::surface_height( tile.terrain );
            if( tile.water && !tile.water->submerged && source.second.empty() && source.vehicle.empty() ) {
                image.floating_item = true;
                image.elevation = fp3d_scene::water_surface_height;
            }
            if( tile.furniture && tile.appliance.empty() ) {
                place_on_furniture( image, tile.furniture->shape );
            }
        }
        if( !source.field_id.empty() ) {
            surface_effect( scene, tile, source.field_id, source.intensity );
        }
        for( const auto &[id, intensity] : source.other_fields ) {
            surface_effect( scene, tile, id, intensity );
        }
        const furn_str_id furniture( source.second );
        const int light = std::max<int>( definition.emission,
                                         furniture.is_valid() ? furniture->light_emitted : 0 );
        if( light > 0 ) {
            scene.lights.push_back( { tile.position, light_kind::fixture, static_cast<float>( light ),
                                      1.2f, tile.terrain } );
        }
    }
    for( const auto &[pos, source] : terrain.storeys ) {
        // Match the current-floor cutaway: do not replace the roof already
        // hidden there with an actual upper-floor slab over the same column.
        if( overhead && pos.z() > terrain.z ) {
            const auto floor = terrain.cells.find( { pos.x(), pos.y() } );
            if( floor != terrain.cells.end() && !floor->second.remembered ) {
                continue;
            }
        }
        const auto &art = artwork.get( source.terrain ).base;
        if( art.terrain.empty() ) {
            continue;
        }
        auto &tile = scene.cells.emplace_back( art );
        tile.position = pos;
        tile.exterior_only = true; // geometry, not a new pick or action target
        tile.known = source.remembered ? knowledge::remembered : knowledge::visible;
        if( !source.furniture.empty() ) {
            tile.furniture = fp3d_furniture::describe( source.furniture );
            tile.furniture_turns = source.furniture_turns;
            const float height = vegetation_height( source.furniture );
            if( height > 0 || source.furniture == "f_lilypad" ) {
                tile.vegetation = source.furniture;
                tile.vegetation_height = height;
            }
        }
        // No synthetic roof on an unobserved adjacent cell.
        tile.ceiling_present = !source.remembered && source.covered &&
                               !terrain.storeys.count( pos + tripoint_rel_ms::above );
        scene.min_z = std::min( scene.min_z, pos.z() );
        scene.max_z = std::max( scene.max_z, pos.z() );
        if( source.remembered ) {
            ++scene.remembered;
        } else {
            ++scene.visible;
        }
    }
    // Match the native snapshot using only same-storey cells delivered to this observer.
    const auto terrain_at = [&]( const tripoint_abs_ms &p ) -> std::string_view {
        if( p.z() == terrain.z ) {
            const auto it = terrain.cells.find( { p.x(), p.y() } );
            if( it != terrain.cells.end() ) {
                return it->second.first;
            }
        } else {
            const auto it = terrain.storeys.find( p );
            if( it != terrain.storeys.end() ) {
                return it->second.terrain;
            }
        }
        return {};
    };
    for( auto &tile : scene.cells ) {
        const bool gutter = tile.terrain == "t_gutter" || tile.terrain == "t_gutter_drop";
        if( !gutter && !fp3d_scene::wooden_wall( tile ) ) {
            continue;
        }
        const auto &def = ter_str_id( tile.terrain ).obj();
        int mask = 0;
        int targets = def.rotate_to_groups.any() ? 0 : CHAR_MAX;
        const std::array<tripoint_rel_ms, 4> dirs{ tripoint_rel_ms::south, tripoint_rel_ms::east,
            tripoint_rel_ms::west, tripoint_rel_ms::north };
        for( size_t i = 0; i < dirs.size(); ++i ) {
            const auto id = terrain_at( tile.position + dirs[i] );
            if( id.empty() ) {
                continue;
            }
            if( gutter ) {
                if( id == "t_gutter" || id == "t_gutter_drop" || id == "t_railing" ) {
                    mask |= 1 << i;
                }
            } else {
                const ter_str_id other( id );
                if( other.is_valid() ) {
                    if( other->in_connect_groups( def.connect_to_groups ) ) {
                        mask |= 1 << i;
                    }
                    if( other->in_connect_groups( def.rotate_to_groups ) ) {
                        targets |= 1 << i;
                    }
                }
            }
        }
        if( gutter ) {
            tile.roof_connections = mask;
        } else {
            cata_tiles::get_rotation_and_subtile( mask, targets, tile.wood_wall_tile.second,
                                                 tile.wood_wall_tile.first );
        }
    }
    connect_ground_terrain( scene );
    connect_ground_fields( scene );
    connect_stairs( scene );
}

fp3d_snapshot::scene_snapshot capture_peer_scene( const peer_view &view,
        const std::vector<peer_pose> &display, bool overhead,
        fp3d_snapshot::scene_snapshot *previous )
{
    using namespace fp3d_snapshot;
    scene_snapshot scene;
    const auto &terrain = view.terrain;
    if( display.empty() || terrain.z != display.front().z ) {
        return scene;
    }
    scene.origin = tile_of( display.front() );
    scene.min_z = scene.max_z = terrain.z;
    scene.player_crouching = display.front().flags & ( peer_pose::crouching | peer_pose::prone );
    scene.player_night_vision = terrain.night_vision ? 1.f : 0.f;
    const auto at = [&]( const tripoint_abs_ms &p ) -> const peer_tile * {
        const auto found = terrain.cells.find( { p.x(), p.y() } );
        return p.z() == terrain.z && found != terrain.cells.end() && !found->second.remembered ?
               &found->second : nullptr;
    };
    const auto *self = at( scene.origin );
    const bool outdoors = terrain.z >= 0 && self && !self->covered;
    if( view.environment ) {
        const auto &env = *view.environment;
        scene.season = static_cast<season_type>( env.season );
        scene.sky = fp3d_sky::sample( time_point::from_turn( env.turn ), terrain.z >= 0 );
        const weather_type_id weather( env.weather );
        if( terrain.z >= 0 && weather.is_valid() ) {
            scene.weather = fp3d_weather::sample( *weather, env.wind_speed, env.wind_direction,
                                                  env.lightning, outdoors );
        }
    }
    // All three cameras use the same authorized map. The peer receives a
    // sparse storey set, so reselect its slabs when entering/leaving the cut.
    scene.peer_terrain_serial = terrain.received_map_serial;
    scene.peer_cutaway = overhead;
    if( previous && scene.peer_terrain_serial &&
        previous->peer_terrain_serial == scene.peer_terrain_serial &&
        previous->peer_cutaway == scene.peer_cutaway &&
        previous->geometry_generation && previous->origin.z() == scene.origin.z() &&
        previous->weather.particles == scene.weather.particles &&
        previous->sprites.size() >= previous->peer_ground_sprites ) {
        // A pose packet contains no new terrain. Move the exact authorized
        // grid and static item/field prefix, dropping all previous actors.
        // Rebuild vehicles and seated poses from the latest transforms below.
        scene.cells = std::move( previous->cells );
        scene.geometry_generation = previous->geometry_generation;
        scene.terrain_layout_generation = previous->terrain_layout_generation;
        scene.stairs_connected = previous->stairs_connected;
        scene.visible = previous->visible;
        scene.remembered = previous->remembered;
        scene.min_z = previous->min_z;
        scene.max_z = previous->max_z;
        scene.weather.columns = std::move( previous->weather.columns );
        scene.lights = std::move( previous->lights );
        scene.sprites = std::move( previous->sprites );
        scene.sprites.resize( previous->peer_ground_sprites );
    } else {
        capture_peer_terrain( scene, terrain, overhead );
    }
    scene.peer_ground_sprites = scene.sprites.size();
    for( const auto &entry : terrain.vehicles ) {
        scene.vehicles.push_back( *entry.second );
        auto &car = scene.vehicles.back();
        update_chassis( car, view );
        ++scene.enumerated_vehicles;
        scene.visible_vehicle_parts += car.parts.size();
        if( !( display.front().flags & ( peer_pose::passenger | peer_pose::driving ) ) ) {
            continue;
        }
        const auto &me = display.front();
        if( me.chassis && me.chassis != entry.first ) {
            continue;
        }
        for( const auto &part : car.parts ) {
            // Use the actual occupied mount, including aisles and other
            // boardable parts. Old rooms only provide the rounded tile.
            if( me.chassis ? ( part.mount_x != me.mount_x || part.mount_y != me.mount_y ) :
                ( part.native_position != scene.origin || part.kind != fp3d_vehicle::role::seat ) ) {
                continue;
            }
            fp3d_camera::rider_pose rider;
            rider.continuous = true;
            rider.seated = true;
            rider.world_x = display.front().x - .5;
            rider.world_y = display.front().y - .5;
            rider.eye = 1.42f;
            rider.vehicle_angle = car.angle_degrees;
            rider.mount_x = part.mount_x;
            rider.mount_y = part.mount_y;
            rider.storey = terrain.z;
            rider.driver = display.front().flags & peer_pose::driving;
            rider.moving = car.velocity_vmi != 0;
            scene.rider = rider;
            break;
        }
    }
    for( const auto &pose : display ) {
        const bool local = &pose == &display.front();
        const auto *floor = at( tile_of( pose ) );
        if( !floor && !local ) {
            continue;
        }
        auto &image = scene.sprites.emplace_back();
        place_actor( image, pose );
        image.kind = sprite_kind::character;
        image.is_avatar = local;
        image.elevation = ( floor ? fp3d_pit::surface_height( floor->first ) : 0.f ) +
                          fp3d_fling::clearance( fp3d_fling::lift( pose.flags ), floor && floor->covered );
        if( pose.outfit ) {
            image.id = pose.outfit->base;
            image.male = pose.outfit->male;
            image.overlays = pose.outfit->overlays;
        } else if( !pose.layers.empty() ) {
            image.id = pose.layers.front();
            image.male = image.id != "player_female";
        }
        if( pose.id <= std::numeric_limits<int>::max() ) {
            image.walk_actor = static_cast<int>( pose.id );
        }
        update_actor_pose( image, pose );
        if( local ) {
            scene.player_offset = *image.realtime_offset;
        }
    }
    scene.collapses = view.collapses;
    if( std::chrono::steady_clock::now() - view.creature_time < std::chrono::seconds( 1 ) ) {
        for( const auto &[id, pose] : view.creatures ) {
            if( pose.layers.empty() || !draw_creature_in_view( view, pose, &display.front() ) ) {
                continue;
            }
            const auto *floor = at( tile_of( pose ) );
            auto &image = scene.sprites.emplace_back();
            place_actor( image, pose );
            image.elevation = ( floor ? fp3d_pit::surface_height( floor->first ) : 0.f ) +
                          fp3d_fling::clearance( fp3d_fling::lift( pose.flags ), floor && floor->covered );
            image.id = pose.layers.front();
            image.display_scale = peer_actor_scale( !pose.stance.empty() );
            if( !pose.stance.empty() ) {
                image.kind = sprite_kind::character;
                image.male = pose.outfit ? pose.outfit->male : image.id != "npc_female";
                if( pose.outfit ) {
                    image.overlays = pose.outfit->overlays;
                }
                if( id <= std::numeric_limits<int>::max() ) {
                    image.walk_actor = static_cast<int>( id );
                }
            } else {
                image.alerted = pose.sees_player && pose.attitude == "hostile" &&
                                image.id != "unknown_monster";
                image.fall_frame = pose.fall_frame;
                image.attack_frame = pose.attack_frame;
                if( !pose.evolution.from.empty() && get_option<bool>( "FP3D_MONSTER_EVOLUTION" ) ) {
                    image.evolution = pose.evolution;
                }
                image.monster_sprite_roll = tile_variation::mix_seed( tile_variation::entity_seed( pose.id ) );
                if( image.id != "unknown_monster" ) {
                    image.zombie_playback_rate = fp3d_creature_walk::playback_rate( pose.speed );
                    if( !pose.size_override || fitted_monster_height( image.id ) > 0.f ) {
                        image.height = fp3d_evolution::original_height( image.id );
                    } else {
                        image.height = body_height( static_cast<creature_size>( pose.size_override ) );
                    }
                }
            }
            update_actor_pose( image, pose, &pose.effects );
        }
    }
    update_peer_offsets( scene, view, display );
    return scene;
}
} // namespace fp3d_multiplayer
