#pragma once
#ifndef CATA_SRC_FP3D_SCENE_CHANGES_H
#define CATA_SRC_FP3D_SCENE_CHANGES_H

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

#include "fp3d_shore_cache.h"
#include "fp3d_snapshot.h"

namespace fp3d_regression
{
// Optional QA only. Compare owned world-space inputs, never screen positions.
// A changed shadow input is not proof that the GPU redrew a shadow map.
class scene_changes
{
    public:
        enum reason : unsigned {
            terrain = 1, furniture = 2, items = 4, light = 8, occlusion = 16,
            material = 32, actors = 64, shadow = 128, fields = 256
        };
        struct update {
            bool baseline = false;
            unsigned global = 0;
            std::map<tripoint_abs_ms, unsigned> blocks;
        };

        update observe( const fp3d_snapshot::scene_snapshot &scene, unsigned atlas,
                        std::uint64_t lighting_revision ) {
            update result;
            result.baseline = !initialized;
            const auto &sky = scene.sky;
            const auto sun = std::make_tuple( sky.visible, sky.sun_x, sky.sun_y, sky.sun_z );
            const auto illumination = std::make_tuple( sky.daylight, sky.twilight, sky.moonlight,
                                      scene.held_light );
            if( initialized ) {
                if( sun != last_sun ) {
                    result.global |= light | shadow;
                }
                if( illumination != last_light ) {
                    result.global |= light;
                }
                if( atlas != last_atlas || lighting_revision != last_pack ) {
                    result.global |= material | shadow;
                }
                if( scene.camera_cutaway != cutaway ) {
                    result.global |= occlusion;
                }
            }
            last_sun = sun;
            last_light = illumination;
            last_atlas = atlas;
            last_pack = lighting_revision;
            cutaway = scene.camera_cutaway;
            if( !initialized || !scene.geometry_generation || generation != scene.geometry_generation ) {
                observe_cells( scene, result );
                generation = scene.geometry_generation;
            }
            observe_dynamic( scene, result );
            initialized = true;
            return result;
        }

    private:
        using grid = fp3d_shore_cache<tripoint_abs_ms>;
        using cell = fp3d_snapshot::cell;
        static unsigned classify( const cell &a, const cell &b ) {
            unsigned mask = 0;
            const auto geometry = []( const cell &c ) {
                return std::tie( c.terrain, c.kind, c.roof_connections, c.ground_connections,
                                 c.wood_wall_tile, c.vegetation, c.vegetation_height, c.pane, c.appliance,
                                 c.ceiling_present, c.glass_ceiling, c.ceiling_surface, c.floor_present,
                                 c.metal_deck_railing, c.open_structure_above, c.open_air, c.goes_up,
                                 c.goes_down, c.is_ramp, c.ramp_delta );
            };
            const auto stairs = []( const cell &c ) {
                const auto s = c.stairs.value_or( fp3d_snapshot::stair_section{} );
                return std::make_tuple( bool( c.stairs ), s.rows, s.width, s.east, s.south );
            };
            if( geometry( a ) != geometry( b ) || !( a.water == b.water ) || stairs( a ) != stairs( b ) ) {
                mask |= terrain | shadow;
            }
            if( bool( a.furniture ) != bool( b.furniture ) ||
                ( a.furniture && ( a.furniture->id != b.furniture->id ||
                                   a.furniture->shape != b.furniture->shape ||
                                   a.furniture_turns != b.furniture_turns ) ) ) {
                mask |= furniture | shadow;
            }
            if( std::tie( a.known, a.exterior_only, a.cutaway_ceiling, a.over_avatar_region ) !=
                std::tie( b.known, b.exterior_only, b.cutaway_ceiling, b.over_avatar_region ) ) {
                mask |= occlusion;
            }
            if( !std::equal( a.ground_fields.begin(), a.ground_fields.end(),
                            b.ground_fields.begin(), b.ground_fields.end(), []( const auto &x, const auto &y ) {
                return std::tie( x.id, x.intensity, x.connections ) == std::tie( y.id, y.intensity, y.connections );
            } ) ) {
                mask |= fields;
            }
            return mask;
        }

        void observe_cells( const fp3d_snapshot::scene_snapshot &scene, update &result ) {
            decltype( cells ) next;
            next.reserve( scene.cells.size() );
            for( const auto &tile : scene.cells ) {
                if( !next.try_emplace( tile.position, tile ).second || !initialized ) {
                    continue;
                }
                const auto old = cells.find( tile.position );
                const unsigned changed = old == cells.end() ? presence( tile ) : classify( old->second, tile );
                if( changed ) {
                    result.blocks[grid::block_of( tile.position )] |= changed;
                }
            }
            for( const auto &entry : cells ) {
                if( !next.count( entry.first ) ) {
                    result.blocks[grid::block_of( entry.first )] |= presence( entry.second );
                }
            }
            cells.swap( next );
        }

        static unsigned presence( const cell &c ) {
            unsigned mask = terrain | occlusion | shadow;
            if( c.furniture ) {
                mask |= furniture;
            }
            if( !c.ground_fields.empty() ) {
                mask |= fields;
            }
            return mask;
        }

        using sprite_key = std::tuple<tripoint_abs_ms, fp3d_snapshot::sprite_kind, std::string, std::string,
              std::uint64_t, std::optional<std::array<float, 2>>, bool, bool, int, float,
              std::vector<std::pair<std::string, std::string>>, bool, bool, std::vector<std::string>>;
        using vehicle_pose = std::tuple<tripoint_abs_ms, std::array<float, 2>, float, int, int,
              float, float, float, float, float, int, bool, bool>;
        using part_key = std::tuple<tripoint_abs_ms, int, int, int, std::string, std::string,
              std::string, fp3d_vehicle::role, bool, bool, bool, bool, float, float, bool>;
        struct dynamic_block {
            // The local character has no billboard in first person.
            std::optional<std::tuple<tripoint_abs_ms, std::array<float, 2>, float, float, float,
                bool, bool>> player;
            std::string held_type;
            std::optional<bool> held_two_handed;
            std::vector<sprite_key> objects;
            std::vector<sprite_key> creatures;
            std::vector<sprite_key> effects;
            std::vector<std::tuple<tripoint_abs_ms, fp3d_snapshot::light_kind, float, float,
                std::optional<std::array<float, 2>>>> sources;
            std::map<vehicle_pose, std::vector<part_key>> vehicles;
        };
        void observe_dynamic( const fp3d_snapshot::scene_snapshot &scene, update &result ) {
            decltype( dynamic ) next;
            using kind = fp3d_snapshot::sprite_kind;
            auto &local = next[grid::block_of( scene.origin )];
            const auto eye = scene.player_eye();
            local.player.emplace( scene.origin, scene.player_offset, eye.x, eye.y, eye.height,
                                  scene.player_crouching, scene.player_underwater );
            local.held_type = scene.held_item_type;
            local.held_two_handed = scene.hud.held_two_handed;
            const auto record_sprite = []( dynamic_block &block, const fp3d_snapshot::sprite &s ) {
                auto &list = s.kind == kind::field ? block.effects :
                             s.kind == kind::item || s.kind == kind::held_item ? block.objects : block.creatures;
                list.emplace_back( s.position, s.kind, s.id, s.variant, s.creature_entity_id, s.realtime_offset,
                                   s.multiple_items, s.revivable, s.field_intensity, s.elevation, s.overlays,
                                   s.alerted, s.bleeding, s.status_icons );
            };
            if( scene.held_item ) {
                record_sprite( local, *scene.held_item );
            }
            for( const auto &s : scene.sprites ) {
                record_sprite( next[grid::block_of( s.position )], s );
            }
            for( const auto &l : scene.lights ) {
                next[grid::block_of( l.position )].sources.emplace_back( l.position, l.kind, l.intensity,
                        l.elevation, l.realtime_offset );
            }
            for( const auto &v : scene.vehicles ) {
                // Trace the native world inputs at each mount, including
                // the part's storey on a ramp. The continuous transform is
                // shared by all occupied blocks, individual edits are local.
                const vehicle_pose pose{ v.origin, v.root_offset, v.angle_degrees, v.pivot_x, v.pivot_y,
                                          v.grade.lift, v.grade.sx, v.grade.sz, v.grade.cosine,
                                          v.steering_degrees, v.velocity_vmi, v.engine_running, v.continuous };
                for( const auto &p : v.parts ) {
                    auto &parts = next[grid::block_of( p.native_position )].vehicles[pose];
                    parts.emplace_back( p.native_position, p.index, p.mount_x, p.mount_y, p.id, p.variant,
                                        p.looks_like, p.kind, p.broken, p.open, p.glazed_door, p.hidden, p.health,
                                        p.visual_open_fraction, p.enabled );
                }
            }
            for( auto &[position, block] : next ) {
                std::sort( block.objects.begin(), block.objects.end() );
                std::sort( block.creatures.begin(), block.creatures.end() );
                std::sort( block.effects.begin(), block.effects.end() );
                std::sort( block.sources.begin(), block.sources.end() );
                for( auto &entry : block.vehicles ) {
                    std::sort( entry.second.begin(), entry.second.end() );
                }
                if( initialized ) {
                    const auto old = dynamic.find( position );
                    if( old == dynamic.end() ) {
                        compare( position, {}, block, result );
                    } else {
                        compare( position, old->second, block, result );
                    }
                }
            }
            for( const auto &entry : dynamic ) {
                if( !next.count( entry.first ) ) {
                    compare( entry.first, entry.second, {}, result );
                }
            }
            dynamic.swap( next );
        }

        static void compare( tripoint_abs_ms position, const dynamic_block &a,
                             const dynamic_block &b, update &result ) {
            unsigned mask = 0;
            if( a.objects != b.objects || a.held_type != b.held_type ||
                a.held_two_handed != b.held_two_handed ) {
                mask |= items;
            }
            if( a.player != b.player || a.creatures != b.creatures || a.vehicles != b.vehicles ) {
                mask |= actors | shadow;
            }
            if( a.sources != b.sources ) {
                mask |= light;
            }
            if( a.effects != b.effects ) {
                mask |= fields;
            }
            if( mask ) {
                result.blocks[position] |= mask;
            }
        }

        bool initialized = false;
        bool cutaway = false;
        unsigned generation = 0;
        unsigned last_atlas = 0;
        std::uint64_t last_pack = 0;
        std::tuple<bool, float, float, float> last_sun{};
        std::tuple<float, float, float, int> last_light{};
        std::unordered_map<tripoint_abs_ms, cell> cells;
        std::unordered_map<tripoint_abs_ms, dynamic_block> dynamic;
};
} // namespace fp3d_regression
#endif
#endif
