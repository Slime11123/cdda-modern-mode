#include "fp3d_iris_materials.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <atomic>
#include <string_view>

#include "fp3d_iris_properties.h"
#include "fp3d_scene.h"
#include "mapdata.h"

namespace fp3d_iris
{
virtual_material terrain_material( const fp3d_snapshot::cell &tile )
{
    virtual_material material;
    if( tile.open_air || tile.terrain.empty() ) {
        return material;
    }
    material.native_id = "cdda:" + tile.terrain;
    if( tile.water || fp3d_scene::water_surface_offset( tile ) < 0.f ) {
        material.shader_id = "minecraft:water";
        material.surface = material_surface::water;
        if( tile.water ) {
            material.deep_water = tile.water->depth == fp3d_snapshot::water_depth::deep;
            material.flowing_water = tile.water->current;
            material.salt_water = tile.water->salt;
            material.sewage = tile.water->sewage;
            material.submerged_water = tile.water->submerged;
        } else {
            material.deep_water = tile.terrain.find( "_dp" ) != std::string::npos;
            material.flowing_water = tile.terrain.find( "_moving_" ) != std::string::npos;
            material.salt_water = tile.terrain.compare( 0, 9, "t_swater_" ) == 0;
            material.sewage = tile.terrain == "t_sewage";
        }
        material.states["depth"] = material.deep_water ? "deep" :
                                   tile.water && tile.water->depth == fp3d_snapshot::water_depth::unspecified ?
                                   "unspecified" : "shallow";
        material.states["flowing"] = material.flowing_water ? "true" : "false";
        material.states["salt"] = material.salt_water ? "true" : "false";
        material.states["sewage"] = material.sewage ? "true" : "false";
        material.states["submerged"] = material.submerged_water ? "true" : "false";
        return material;
    }
    using kind = fp3d_snapshot::terrain_kind;
    if( tile.kind == kind::glass || ( tile.kind == kind::window &&
                                     tile.pane == fp3d_snapshot::window_pane::glazed ) ) {
        material.surface = material_surface::transparent;
        material.shader_id = "minecraft:glass";
    } else if( const auto pavement = fp3d_scene::classify_pavement( tile.terrain );
               pavement != fp3d_scene::pavement_surface::none ) {
        material.shader_id = pavement == fp3d_scene::pavement_surface::asphalt ?
                             "minecraft:black_concrete" : "minecraft:gray_concrete";
    } else if( tile.terrain == "t_grass" || tile.terrain == "t_dirt" || tile.terrain == "t_sand" ) {
        material.shader_id = tile.terrain == "t_grass" ? "minecraft:grass_block" :
                             tile.terrain == "t_dirt" ? "minecraft:dirt" : "minecraft:sand";
    }
    return material;
}

virtual_material distant_water_material( const std::string &terrain, bool deep )
{
    const ter_str_id id( terrain );
    fp3d_snapshot::cell tile;
    tile.terrain = terrain;
    if( id.is_valid() ) {
        tile.water = fp3d_snapshot::terrain_water( id.obj() );
    }
    if( !tile.water ) {
        using depth = fp3d_snapshot::water_depth;
        tile.water = fp3d_snapshot::water_traits{ deep ? depth::deep : depth::shallow };
    }
    return terrain_material( tile );
}

virtual_material vegetation_material( std::string_view id, bool tree )
{
    virtual_material material;
    material.native_id = "cdda:";
    material.native_id += id;
    material.shader_id = tree ? "minecraft:oak_leaves" :
                         id == "f_lilypad" ? "minecraft:lily_pad" : "minecraft:short_grass";
    if( tree ) {
        material.states.emplace( "waterlogged", "false" );
    }
    return material;
}

material_id_map::material_id_map( const std::vector<material_rule> &rules )
{
    static std::atomic<std::uint64_t> next_identity{ 1 };
    identity_ = next_identity.fetch_add( 1, std::memory_order_relaxed );
    for( const auto &rule : rules ) {
        if( rule.conditional ) {
            continue;
        }
        for( const std::string_view text : rule.selectors ) {
            const auto first = text.find( ':' );
            const auto second = first == text.npos ? first : text.find( ':', first + 1 );
            const auto equals = text.find( '=' );
            const bool namespaced = first != text.npos && ( equals == text.npos || second < equals );
            const auto end_of_id = namespaced ? second : first;
            const auto id = text.substr( 0, end_of_id );
            if( id.empty() || id.front() == '%' || id.front() == ':' || id.find( '=' ) != id.npos ||
                id.back() == ':' ) {
                ++unsupported_;
                continue;
            }
            selector candidate{ rule.id, {} };
            bool valid = true;
            if( end_of_id != text.npos ) {
                auto constraints = text.substr( end_of_id + 1 );
                valid = !constraints.empty();
                while( !constraints.empty() ) {
                    const auto next = constraints.find( ':' );
                    const auto constraint = constraints.substr( 0, next );
                    const auto split = constraint.find( '=' );
                    if( split == constraint.npos || split == 0 || split + 1 == constraint.size() ) {
                        valid = false;
                        break;
                    }
                    auto [state, inserted] = candidate.states.try_emplace(
                            std::string( constraint.substr( 0, split ) ) );
                    if( !inserted ) {
                        valid = false;
                        break;
                    }
                    auto values = constraint.substr( split + 1 );
                    for( ;; ) {
                        const auto comma = values.find( ',' );
                        const auto value = values.substr( 0, comma );
                        if( value.empty() ) {
                            valid = false;
                            break;
                        }
                        state->second.emplace_back( value );
                        if( comma == values.npos ) {
                            break;
                        }
                        values.remove_prefix( comma + 1 );
                    }
                    if( !valid || next == constraints.npos ) {
                        break;
                    }
                    constraints.remove_prefix( next + 1 );
                    valid = !constraints.empty();
                }
            }
            if( valid ) {
                const auto name = namespaced ? std::string( id ) : "minecraft:" + std::string( id );
                selectors_[name].push_back( std::move( candidate ) );
            } else {
                ++unsupported_;
            }
        }
    }
}

std::optional<int> material_id_map::resolve( const virtual_material &material ) const
{
    for( const auto *id : { &material.native_id, &material.shader_id } ) {
        const auto bucket = selectors_.find( *id );
        if( bucket == selectors_.end() ) {
            continue;
        }
        const selector *best = nullptr;
        for( const auto &candidate : bucket->second ) {
            if( best && candidate.states.size() <= best->states.size() ) {
                continue;
            }
            const bool matches = std::all_of( candidate.states.begin(), candidate.states.end(),
            [&]( const auto &constraint ) {
                const auto state = material.states.find( constraint.first );
                return state != material.states.end() &&
                       std::find( constraint.second.begin(), constraint.second.end(), state->second ) !=
                       constraint.second.end();
            } );
            if( matches ) {
                best = &candidate;
            }
        }
        if( best ) {
            return best->id;
        }
    }
    return std::nullopt;
}

namespace
{
struct stained_glass_variant {
    std::string_view terrain_prefix;
    const char *shader_id;
    std::array<float, 3> tint;
};

const stained_glass_variant *find_stained_glass( std::string_view id )
{
    static constexpr std::array<stained_glass_variant, 3> variants{{
        { "t_window_stained_green", "minecraft:green_stained_glass", { .36f, .82f, .45f } },
        { "t_window_stained_red", "minecraft:red_stained_glass", { .88f, .34f, .32f } },
        { "t_window_stained_blue", "minecraft:blue_stained_glass", { .37f, .57f, .90f } }
    }};
    const auto match = std::find_if( variants.begin(), variants.end(), [id]( const auto &variant ) {
        return id.substr( 0, variant.terrain_prefix.size() ) == variant.terrain_prefix;
    } );
    return match == variants.end() ? nullptr : &*match;
}
} // namespace

std::optional<std::array<float, 3>> stained_glass_tint( std::string_view id )
{
    const auto *variant = find_stained_glass( id );
    return variant ? std::optional( variant->tint ) : std::nullopt;
}

std::optional<int> glass_material_id( const material_id_map &materials, const std::string &id )
{
    virtual_material glass;
    glass.native_id = "cdda:" + id;
    glass.surface = material_surface::transparent;
    if( const auto *variant = find_stained_glass( id ) ) {
        glass.shader_id = variant->shader_id;
    } else if( id.find( "frosted" ) != std::string::npos ) {
        glass.shader_id = "minecraft:white_stained_glass";
    } else if( id.find( "vitrified" ) != std::string::npos || id.find( "tinted" ) != std::string::npos ) {
        glass.shader_id = "minecraft:tinted_glass";
    }
    if( const auto material = materials.resolve( glass ) ) {
        return material;
    }
    glass.shader_id = "minecraft:glass";
    if( const auto material = materials.resolve( glass ) ) {
        return material;
    }
    glass.shader_id = "minecraft:glass_pane";
    if( const auto material = materials.resolve( glass ) ) {
        return material;
    }
    // Some packs classify only stained glass in their translucent program.
    // White glass supplies that branch while the pane still provides its own color.
    glass.shader_id = "minecraft:white_stained_glass";
    if( const auto material = materials.resolve( glass ) ) {
        return material;
    }
    glass.shader_id = "minecraft:stained_glass";
    return materials.resolve( glass );
}

bool material_id_map::has_selector( const std::string &id ) const
{
    return selectors_.count( id ) != 0;
}

size_t material_id_map::unsupported_selectors() const
{
    return unsupported_;
}
} // namespace fp3d_iris
#endif
