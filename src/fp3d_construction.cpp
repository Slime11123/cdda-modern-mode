#include "fp3d_ui_language.h"
#include "fp3d_construction.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <set>
#include "avatar.h"
#include "cata_scope_helpers.h"
#include "construction.h"
#include "creature_tracker.h"
#include "realtime_modal_input.h"
#include "color.h"
#include "construction_group.h"
#include "construction_category.h"
#include "output.h"
#include "requirements.h"
#include "scoped_rng.h"
#include "skill.h"
#include "fp3d_compositor.h"
#include "fp3d_input.h"
#include "fp3d_interaction.h"
#include "game.h"
#include "input_context.h"
#include "inventory.h"
#include "map.h"
#include "mapdata.h"
#include "ui_manager.h"
namespace fp3d_construction
{
std::vector<project> catalogue()
{
    std::vector<project> result;
    std::map<construction_group_str_id, size_t> seen;
    const auto valid_tile = []( const std::string & id, bool furniture ) {
        return furniture ? !furn_str_id( id ).is_null() && furn_str_id( id ).is_valid() :
               !ter_str_id( id ).is_null() && ter_str_id( id ).is_valid();
    };
    for( const auto &entry : get_constructions() ) {
        if( !entry.on_display || !entry.group.is_valid() ) {
            continue;
        }
        const auto [it, added] = seen.emplace( entry.group, result.size() );
        if( added ) {
            result.push_back( { entry.group, entry.group->name(), entry.category->name(), {} } );
        }
        std::string &tile = result[it->second].tile;
        if( valid_tile( entry.post_terrain, entry.post_is_furniture ) ) {
            tile = entry.post_terrain;
        } else if( tile.empty() ) {
            const auto pre = std::find_if( entry.pre_terrain.begin(), entry.pre_terrain.end(),
            [&]( const std::string & id ) {
                return valid_tile( id, entry.pre_is_furniture );
            } );
            if( pre != entry.pre_terrain.end() ) {
                tile = *pre;
            }
        }
    }
    std::sort( result.begin(), result.end(), []( const auto & a, const auto & b ) {
        return a.name < b.name;
    } );
    return result;
}
static std::string make_details( const construction_group_str_id &group, avatar *crafter,
                                 std::vector<fp3d_crafting::detail_row> *rows )
{
    scoped_rng_restore restore_rng;
    const inventory *available = crafter ? &crafter->crafting_inventory() : nullptr;
    std::string result;
    int stage = 0;
    for( const auto &entry : get_constructions() ) {
        if( entry.group != group || !entry.on_display ) {
            continue;
        }
        result += fp3d_ui::text( "Stage ", "阶段 " ) + std::to_string( ++stage ) + "\n";
        const bool live = crafter && get_creature_tracker().continuous_projection();
        if( live && !realtime_construction_supported( entry ) ) {
            result += colorize( fp3d_ui::text( "This stage is unavailable in real time.",
                                "实时模式暂不支持此阶段。" ), c_yellow ) + "\n";
            continue;
        }
        int progress = -1;
        if( live ) {
            map &here = get_map();
            for( const auto &p : here.points_in_radius( crafter->pos_bub(), 1 ) ) {
                const partial_con *pc = here.partial_con_at( p );
                if( pc && pc->id == entry.id && realtime_construction_site_valid( *crafter, entry, p ) ) {
                    progress = std::max( progress, pc->counter / 100000 );
                }
            }
        }
        if( progress >= 0 ) {
            result += colorize( fp3d_ui::text( "Resume nearby without paying again. Progress ",
                                "附近可续建，无需重复投入材料。进度 " ) + std::to_string( progress ) + "%",
                                c_green ) + "\n";
        } else if( crafter ) {
            result += player_can_build( *crafter, *available, entry, true ) ?
                      colorize( fp3d_ui::text( "Materials, tools, and knowledge meet this stage's requirements.", "材料、工具与知识：已满足该阶段需求。" ), c_green ) + "\n" :
                      colorize( fp3d_ui::text( "Materials, tools, or knowledge are missing for this stage.", "材料、工具与知识：尚未满足该阶段需求。" ), c_red ) + "\n";
        }
        for( const auto &line : entry.get_folded_time_string( 60 ) ) {
            result += line + "\n";
        }
        for( const auto &skill : entry.required_skills ) {
            result += skill.first->name() + " " + std::to_string( skill.second ) + "\n";
        }
        result += entry.pre_note.translated() + "\n";
        if( rows && available ) {
            rows->push_back( { std::move( result ), {} } );
            result.clear();
            fp3d_crafting::append_tool_and_component_rows( *rows, *entry.requirements, *available,
                    is_crafting_component, 1, false );
        } else if( available ) {
            // Match the original construction menu's green/red material and tool
            // alternatives, rather than printing an uncolored requirement list.
            constexpr int preview_width = 76;
            for( const std::string &line : entry.requirements->get_folded_tools_list(
                     preview_width, c_light_gray, *available ) ) {
                result += line + "\n";
            }
            for( const std::string &line : entry.requirements->get_folded_components_list(
                     preview_width, c_light_gray, *available, is_crafting_component ) ) {
                result += line + "\n";
            }
        } else {
            result += entry.requirements->list_all() + "\n";
        }
    }
    if( crafter && stage > 0 ) {
        result += fp3d_ui::text( "Location and lighting are checked when you pick a build tile.\n", "位置与光照在选择施工位置时检查。\n" );
    }
    return result;
}
std::string details( const construction_group_str_id &group, avatar *crafter )
{
    return make_details( group, crafter, nullptr );
}

std::vector<fp3d_crafting::detail_row> details_with_icons( const construction_group_str_id &group,
        avatar &crafter )
{
    std::vector<fp3d_crafting::detail_row> rows;
    std::string footer = make_details( group, &crafter, &rows );
    if( !footer.empty() ) {
        rows.push_back( { std::move( footer ), {} } );
    }
    return rows;
}

bool preview_allowed( avatar &you, map &here, const construction &project,
                      const fp3d_targeting::target &target )
{
    scoped_rng_restore restore_rng;
    if( get_creature_tracker().continuous_projection() ) {
        const auto site = here.get_bub( target.position );
        return fp3d_interaction::valid( target, you, here ) &&
               realtime_construction_site_valid( you, project, site ) &&
               ( here.partial_con_at( site ) || player_can_build( you, you.crafting_inventory(), project, true ) );
    }
    return fp3d_interaction::valid( target, you, here ) &&
           can_construct( project, here.get_bub( target.position ) ) &&
           player_can_build( you, you.crafting_inventory(), project, true );
}
std::optional<fp3d_snapshot::cell> terrain_preview( const construction &project,
        const tripoint_abs_ms &position )
{
    if( project.post_is_furniture ) {
        const auto furniture = fp3d_furniture::describe( project.post_terrain );
        if( !furniture ) {
            return std::nullopt;
        }
        fp3d_snapshot::cell result;
        result.position = position;
        result.terrain = "t_floor";
        result.floor_present = false;
        result.furniture = furniture;
        return result;
    }
    const ter_str_id terrain( project.post_terrain );
    if( terrain.is_null() || !terrain.is_valid() ) {
        return std::nullopt;
    }
    const auto &definition = terrain.obj();
    // These need multi-cell post-effects or a dedicated plant model.
    for( const auto flag : {
             ter_furn_flag::TFLAG_NO_FLOOR, ter_furn_flag::TFLAG_NO_FLOOR_WATER,
             ter_furn_flag::TFLAG_GOES_DOWN,
             ter_furn_flag::TFLAG_RAMP_DOWN,
             ter_furn_flag::TFLAG_TREE, ter_furn_flag::TFLAG_YOUNG, ter_furn_flag::TFLAG_SHRUB,
             ter_furn_flag::TFLAG_FLOWER
         } ) {
        if( definition.has_flag( flag ) ) {
            return std::nullopt;
        }
    }
    fp3d_snapshot::cell result;
    result.position = position;
    result.terrain = terrain.str();
    result.kind = fp3d_snapshot::terrain_shape( result.terrain );
    result.goes_up = definition.has_flag( ter_furn_flag::TFLAG_GOES_UP );
    result.is_ramp = definition.has_flag( ter_furn_flag::TFLAG_RAMP ) ||
                     definition.has_flag( ter_furn_flag::TFLAG_RAMP_UP );
    result.ramp_delta = result.is_ramp ? 1 : 0;
    if( result.kind == fp3d_snapshot::terrain_kind::obstacle ) {
        return std::nullopt;
    }
    if( result.kind == fp3d_snapshot::terrain_kind::window ) {
        result.pane = !definition.has_flag( ter_furn_flag::TFLAG_TRANSPARENT ) ?
                      fp3d_snapshot::window_pane::covered : definition.movecost > 0 ?
                      fp3d_snapshot::window_pane::opening : fp3d_snapshot::window_pane::glazed;
    }
    return result;
}

fp3d_scene::blueprint placement_preview( const construction &project,
        const tripoint_abs_ms &position, bool valid )
{
    fp3d_scene::blueprint result;
    result.position = position;
    result.valid = valid;
    result.name = fp3d_ui::text( "Construction preview: ", "建造预览：" ) + project.group->name();
    result.terrain = terrain_preview( project, position );
    const ter_str_id terrain( project.post_terrain );
    result.height = project.post_is_furniture ? 1.0f :
                    terrain.is_valid() && terrain->movecost == 0 ? fp3d_camera::floor_height : .12f;
    // These native projects have conditional post-effects instead of a fixed
    // post_terrain. Do not inspect/generate the destination level to predict it.
    if( !result.terrain ) {
        if( project.group == construction_group_str_id( "dig_downstair" ) ||
            project.group == construction_group_str_id( "mine_downstair" ) ||
            ( terrain.is_valid() && terrain->has_flag( ter_furn_flag::TFLAG_GOES_DOWN ) ) ) {
            result.vertical_hint = -1;
            result.name += fp3d_ui::text( " (Builds downward; the base game determines the outcome)", "（向下施工范围，完工结果由原版决定）" );
        } else if( project.group == construction_group_str_id( "mine_upstair" ) ) {
            result.vertical_hint = 1;
            result.name += fp3d_ui::text( " (Builds upward; the base game determines the outcome)", "（向上施工范围，完工结果由原版决定）" );
        }
    }
    return result;
}

std::optional<tripoint_bub_ms> choose( const std::map<tripoint_bub_ms, const construction *>
                                       &valid, unsigned &furniture_turns )
{
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_abs();
    fp3d_input::world_gestures().cancel();
    fp3d_compositor::set_input_context( "FP3D_BUILD" );
    on_out_of_scope reset( []() {
        fp3d_compositor::set_blueprint( std::nullopt );
        fp3d_input::world_gestures().cancel();
        fp3d_compositor::set_input_context( "DEFAULTMODE" );
        g->invalidate_main_ui_adaptor();
    } );
    input_context context( "FP3D_BUILD", keyboard_mode::keycode );
    context.register_action( "QUIT" );
    context.register_action( "FP3D_INTERACT" );
    context.register_action( "FP3D_ATTACK" );
    context.register_action( "FP3D_BUILD_ROTATE" );
    context.register_action( "ANY_INPUT" );
    while( fp3d_compositor::turn_based() && !you.is_dead_state() && you.pos_abs() == origin ) {
        const auto candidate = fp3d_compositor::interaction_target();
        std::optional<tripoint_bub_ms> position;
        bool allowed = false;
        fp3d_scene::blueprint preview;
        preview.position = origin;
        preview.name = fp3d_ui::text( "Construction preview: aim at an adjacent tile", "建造预览：瞄准相邻目标格" );
        if( candidate ) {
            position = here.get_bub( candidate->position );
            const auto match = valid.find( *position );
            allowed = match != valid.end() && preview_allowed( you, here, *match->second, *candidate );
            preview.position = candidate->position;
            preview.valid = allowed;
            if( match != valid.end() ) {
                const construction &con = *match->second;
                preview = placement_preview( con, candidate->position, allowed );
                if( preview.terrain && preview.terrain->furniture ) {
                    preview.terrain->furniture_turns = furniture_turns;
                    if( fp3d_compositor::overhead() ) {
                        preview.name += fp3d_ui::text( " / Right-click to rotate", " / 右键旋转" );
                    }
                }
            }
        }
        const bool furniture_preview = preview.terrain && preview.terrain->furniture;
        fp3d_compositor::set_blueprint( std::move( preview ) );
        g->invalidate_main_ui_adaptor();
        ui_manager::redraw();
        const auto &action = context.handle_input( 16 );
        if( action == "QUIT" || ( get_creature_tracker().continuous_projection() &&
                                 realtime::modal_input_interrupted() ) ) {
            return std::nullopt;
        }
        if( action == "FP3D_BUILD_ROTATE" && fp3d_compositor::overhead() && furniture_preview ) {
            furniture_turns = ( furniture_turns + 1 ) % 4;
        }
        if( allowed && ( action == "FP3D_INTERACT" || action == "FP3D_ATTACK" ) ) {
            const auto current = fp3d_compositor::interaction_target();
            if( current && current->position == candidate->position &&
                preview_allowed( you, here, *valid.at( *position ), *current ) ) {
                return position;
            }
        }
    }
    return std::nullopt;
}
}
#endif
