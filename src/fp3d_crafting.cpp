#include "fp3d_ui_language.h"
#include "fp3d_crafting.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <climits>
#include <type_traits>
#include <utility>
#include "avatar.h"
#include "cata_utility.h"
#include "calendar.h"
#include "realtime_work_display.h"
#include "crafting.h"
#include "color.h"
#include "crafting_gui.h"
#include "creature_tracker.h"
#include "uistate.h"
#include "scoped_rng.h"
#include "rng.h"
#include "itype.h"
#include "inventory.h"
#include "item.h"
#include "localized_comparator.h"
#include "output.h"
#include "recipe.h"
#include "activity_actor_definitions.h"
#include "realtime_regions.h"
#include "game.h"
#include "npc.h"
#include "craft_command.h"
#include "recipe_dictionary.h"
#include "realtime_craft_choices.h"
#include "realtime_craft_output.h"
#include "realtime_modal_input.h"
#include "uilist.h"
#include "requirements.h"
#include "skill.h"
#include "translations.h"
namespace fp3d_crafting
{
entry describe( const recipe_id &rec, int difficulty )
{
    // result_name() constructs a random item variant. Read type metadata
    // instead so opening the catalogue does not consume gameplay RNG.
    const std::string name = !rec->name_.empty() ? rec->name_.translated() :
                                 rec->result()->nname( 1 );
    return { rec->ident(), rec->result(), rec->variant(), remove_color_tags( name ),
                            rec->skill_used.is_null() ? fp3d_ui::text( "No primary skill", "无主技能" ) : rec->skill_used->name(),
                            difficulty, rec->category,
                            rec->category.str().empty() || rec->category.str() == "CC_*" ? fp3d_ui::text( "Uncategorized", "未分类" ) :
                            _( rec->category.str().substr( 3 ) ) };
}

std::vector<entry> capture( const avatar &you )
{
    // Native crafting inventory builds temporary item variants. This is a
    // main-thread read-only preview; actual crafting runs outside this scope.
    scoped_rng_restore restore_rng;
    std::vector<entry> result;
    for( const recipe *rec : you.get_group_available_recipes() ) {
        if( rec->obsolete || rec->is_nested() ) {
            continue;
        }
        result.push_back( describe( rec->ident(), rec->get_difficulty( you ) ) );
    }
    std::sort( result.begin(), result.end(), []( const auto & a, const auto & b ) {
        return a.name < b.name || ( a.name == b.name && a.id.str() < b.id.str() );
    } );
    return result;
}
std::set<recipe_id> craftable( const avatar &you, const std::vector<entry> &recipes, int batch )
{
    scoped_rng_restore restore_rng;
    const bool live = get_creature_tracker().continuous_projection();
    std::set<recipe_id> result;
    for( const auto &row : recipes ) {
        const auto &rec = *row.id;
        if( ( !live || rec.supports_realtime_crafting() ) &&
            ( !rec.is_practice() || rec.skill_used.is_null() ||
              you.get_skill_level( rec.skill_used ) >= rec.get_difficulty( you ) ) &&
            you.can_start_craft( &rec, recipe_filter_flags::none, batch ) ) {
            result.insert( row.id );
        }
    }
    return result;
}

bool is_favorite( const recipe_id &id )
{
    return uistate.favorite_recipes.count( id ) != 0;
}
bool set_favorite( const avatar &you, const recipe_id &id, bool favorite )
{
    if( !id.is_valid() || id->obsolete || id->is_nested() ) {
        return false;
    }
    scoped_rng_restore restore_rng;
    if( !you.get_group_available_recipes().contains( &*id ) ) {
        return false;
    }
    if( favorite ) {
        uistate.favorite_recipes.insert( id );
        uistate.read_recipes.insert( id );
    } else {
        uistate.favorite_recipes.erase( id );
    }
    return true;
}
std::string details( const recipe_id &id )
{
    if( !id.is_valid() ) {
        return {};
    }
    // Native requirement formatting constructs temporary component items too.
    scoped_rng_restore restore_rng;
    return remove_color_tags( id->description.translated() + "\n" +
                              id->simple_requirements().list_all() );
}
namespace
{
template<typename T>
itype_id requirement_icon( const T &requirement )
{
    if constexpr( std::is_same_v<T, quality_requirement> ) {
        // Qualities can be fulfilled by many unrelated tool types.
        return itype_id::NULL_ID();
    } else {
        return requirement.type;
    }
}

template<typename T>
bool has_marked_alternative( const std::vector<T> &group )
{
    return std::any_of( group.begin(), group.end(), []( const T & alternative ) {
        return alternative.available == available_status::a_true;
    } );
}

template<typename T, typename Filter>
void append_requirement_rows( std::vector<detail_row> &rows, const std::vector<std::vector<T>> &groups,
                              const inventory &available, const Filter &filter, int batch, bool missing_only,
                              const char *heading = nullptr )
{
    if( groups.empty() ) {
        return;
    }
    bool row_written = false;
    for( const auto &group : groups ) {
        if( group.empty() ) {
            continue;
        }
        const bool has_one = has_marked_alternative( group );
        if( missing_only && has_one ) {
            continue;
        }
        if( heading && !row_written ) {
            rows.push_back( { heading, {} } );
        }
        detail_row row{ missing_only ? ( row_written ? _( "and " ) : "" ) : "› ", {} };
        row_written = true;
        if( missing_only ) {
            for( const T &alternative : group ) {
                row.alternatives.push_back( { alternative.to_string(), requirement_icon( alternative ) } );
            }
        } else {
            std::vector<detail_piece> present;
            std::vector<detail_piece> absent;
            for( const T &alternative : group ) {
                const itype_id icon = requirement_icon( alternative );
                int count = 0;
                if constexpr( std::is_same_v<T, item_comp> ) {
                    count = item::count_by_charges( icon ) ? available.charges_of( icon, INT_MAX, filter ) :
                            available.amount_of( icon, false, INT_MAX, filter );
                }
                const nc_color color = alternative.get_color( has_one, available, filter, batch );
                detail_piece piece{ colorize( alternative.to_string( batch, count ), color ), icon };
                auto &pieces = alternative.has( available, filter, batch ) ? present : absent;
                if( std::none_of( pieces.begin(), pieces.end(), [&]( const detail_piece & previous ) {
                    return previous.text == piece.text && previous.icon == piece.icon;
                } ) ) {
                    pieces.push_back( std::move( piece ) );
                }
            }
            const auto order = []( const detail_piece &a, const detail_piece &b ) {
                return localized_compare( a.text, b.text );
            };
            std::sort( present.begin(), present.end(), order );
            std::sort( absent.begin(), absent.end(), order );
            row.alternatives = std::move( present );
            for( auto &piece : absent ) {
                row.alternatives.push_back( std::move( piece ) );
            }
        }
        rows.push_back( std::move( row ) );
    }
}

std::string make_details( const recipe_id &id, const avatar &crafter, int batch_size,
                          std::vector<detail_row> *rows )
{
    if( !id.is_valid() || batch_size < 1 || batch_size > 50 ) {
        return {};
    }
    scoped_rng_restore restore_rng;
    std::string result = ( batch_size == 1 ? fp3d_ui::text( "Single Batch", "单批" ) : std::to_string( batch_size ) + fp3d_ui::text( " batches", "批" ) ) +
                         std::string( fp3d_ui::text( "Estimated time: ", "预计耗时：" ) ) +
                         realtime::craft_time_text( crafter, *id, batch_size ) + "\n";
    for( const auto &skill : id->required_skills ) {
        result += fp3d_ui::text( "Required skills: ", "所需技能：" ) + skill.first->name() + " " + std::to_string( skill.second ) + "\n";
    }
    for( const auto &entry : {
             std::pair{ fp3d_ui::text( "Required proficiencies: ", "必需熟练度：" ), id->required_proficiencies_string( &crafter ) },
             std::pair{ fp3d_ui::text( "Available proficiencies: ", "可用熟练度：" ), id->used_proficiencies_string( &crafter ) },
             std::pair{ fp3d_ui::text( "Missing proficiencies: ", "缺少熟练度：" ), id->missing_proficiencies_string( &crafter ) }
         } ) {
        if( !entry.second.empty() ) {
            result += entry.first + entry.second + "\n";
        }
    }
    if( crafter.lighting_craft_speed_multiplier( *id ) <= 0 ) {
        result += fp3d_ui::text( "Not enough light to craft this recipe.\n", "当前光线不足，无法制作此配方。\n" );
    }
    if( crafter.morale_crafting_speed_multiplier( *id ) <= 0 ) {
        result += fp3d_ui::text( "Morale is too low to craft this recipe.\n", "当前士气不足，无法制作此配方。\n" );
    }
    const inventory &available = crafter.crafting_inventory();
    const auto filter = id->get_component_filter( recipe_filter_flags::none );
    // Requirement checks cache availability inside their data; keep previews
    // local so they cannot change another native crafting menu's checks.
    const auto deduped = id->deduped_requirements();
    const bool materials = deduped.can_make_with_inventory( available, filter, batch_size,
                           craft_flags::start_only );
    result += materials ? colorize( fp3d_ui::text( "Starting materials and tools: available.", "开工材料与工具：已满足。" ), c_green ) + "\n" :
              colorize( fp3d_ui::text( "Starting materials and tools: missing.", "开工材料与工具：尚未满足。" ), c_red ) + "\n";
    std::vector<detail_row> missing_rows;
    if( !materials ) {
        const auto needed = id->simple_requirements() * static_cast<unsigned>( batch_size );
        needed.can_make_with_inventory( available, filter, 1, craft_flags::start_only );
        const std::string missing = needed.list_missing();
        if( rows && !missing.empty() ) {
            missing_rows.push_back( { fp3d_ui::text( "Still needed:", "当前缺少：" ), {} } );
            append_requirement_rows( missing_rows, needed.get_tools(), available, filter, 1, true,
                                     _( "These tools are missing:" ) );
            append_requirement_rows( missing_rows, needed.get_qualities(), available, filter, 1, true,
                                     _( "These tools are missing:" ) );
            append_requirement_rows( missing_rows, needed.get_components(), available, filter, 1, true,
                                     _( "These components are missing:" ) );
        } else {
            result += missing.empty() ? fp3d_ui::text( "Available items can't satisfy the required combination of materials.\n", "现有物品无法同时满足所需材料组合。\n" ) :
                      fp3d_ui::text( "Still needed:\n", "当前缺少：\n" ) + missing;
        }
    }
    if( deduped.is_too_complex() ) {
        result += fp3d_ui::text( "Complex combinations still require confirmation in the classic menu.\n", "复杂材料组合仍需原版确认。\n" );
    }
    if( rows ) {
        rows->push_back( { std::move( result ), {} } );
        for( auto &line : missing_rows ) {
            rows->push_back( std::move( line ) );
        }
        const std::string description = id->description.translated();
        if( !description.empty() ) {
            rows->push_back( { description, {} } );
        }

        // Run native requirement checks on a private copy, as the classic
        // display path does to populate the availability colors.
        append_tool_and_component_rows( *rows, id->simple_requirements(), available, filter,
                                        batch_size, true );
        return {};
    }
    // Plain-text callers need the full batch counts. The visual menu uses
    // the icon rows above and preserves its availability colors.
    return remove_color_tags( result + "\n" + id->description.translated() + "\n" +
                              ( id->simple_requirements() * static_cast<unsigned>( batch_size ) ).list_all() );
}
} // namespace

std::string details( const recipe_id &id, const avatar &crafter, int batch_size )
{
    return make_details( id, crafter, batch_size, nullptr );
}

std::vector<detail_row> details_with_icons( const recipe_id &id, const avatar &crafter, int batch_size )
{
    std::vector<detail_row> result;
    make_details( id, crafter, batch_size, &result );
    return result;
}

void append_tool_and_component_rows( std::vector<detail_row> &rows,
                                    const requirement_data &source, const inventory &available,
                                    const std::function<bool( const item & )> &filter, int batch_size,
                                    bool restrict_volume )
{
    const requirement_data requirements = source;
    const auto tool_filter = return_true<item>;
    requirements.can_make_with_inventory( available, tool_filter, 1, craft_flags::none, restrict_volume );
    rows.push_back( { _( "Tools required:" ), {} } );
    if( requirements.get_qualities().empty() && requirements.get_tools().empty() ) {
        rows.push_back( { "› " + colorize( _( "NONE" ), c_green ), {} } );
    } else {
        append_requirement_rows( rows, requirements.get_qualities(), available, tool_filter, 1, false );
        append_requirement_rows( rows, requirements.get_tools(), available, tool_filter, batch_size,
                                 false );
    }
    requirements.can_make_with_inventory( available, filter, 1, craft_flags::none, restrict_volume );
    append_requirement_rows( rows, requirements.get_components(), available, filter, batch_size,
                             false, _( "Components required:" ) );
}

bool resume( avatar &actor, item_location target, const std::string &tank_key )
{
    if( !get_creature_tracker().continuous_projection() || !target || !target->is_craft() ||
        square_dist( target.pos_abs(), actor.pos_abs() ) > 1 || target.pos_abs().z() != actor.posz() ||
        !target->is_owned_by( actor, true ) ) {
        return false;
    }
    const auto busy = [&]( const Character &other ) {
        return other.activity.id() == activity_id( "ACT_CRAFT" ) && !other.activity.targets.empty() &&
               other.activity.targets.front() && &*other.activity.targets.front() == &*target;
    };
    if( busy( get_avatar() ) ) {
        return false;
    }
    for( const npc &worker : g->all_npcs() ) {
        if( busy( worker ) ) {
            return false;
        }
    }
    for( const auto &guest : realtime::online_guests() ) {
        if( busy( *guest.second ) ) {
            return false;
        }
    }
    if( !crafting_allowed( actor, target->get_making() ) || !actor.can_continue_craft( *target ) ) {
        return false;
    }
    if( !tank_key.empty() && !realtime::valid_craft_tank_request( actor, *target, tank_key ) ) {
        return false;
    }
    actor.assign_activity( craft_activity_actor( target, false ) );
    if( actor.activity.id() != activity_id( "ACT_CRAFT" ) ) {
        return false;
    }
    // ACT_CRAFT reserves str_values for its workbench. Keep the selection
    // on this attempt, not on the project left behind by cancellation.
    if( !tank_key.empty() ) {
        actor.activity.name = tank_key;
    }
    return true;
}

bool start( avatar &you, const recipe_id &id, int batch_size, std::string &error,
            std::optional<tripoint_bub_ms> position, bool repeat, bool recraft )
{
    error.clear();
    if( you.is_dead_state() || you.in_sleep_state() || you.activity || !id.is_valid() || batch_size < 1 || batch_size > 50 ||
        id->obsolete || id->is_nested() ) {
        error = fp3d_ui::text( "The recipe, batch size, or character state is invalid. Refresh Crafting.", "配方、批量或人物状态无效，请刷新制作页。" );
        return false;
    }
    const bool realtime = get_creature_tracker().continuous_projection();
    if( realtime && !id->supports_realtime_crafting() ) {
        error = fp3d_ui::text( "This recipe needs output handling that is unavailable in realtime crafting.",
                               "这道配方的产物需要实时制作暂未支持的处理方式。" );
        return false;
    }
    const auto eligible = [&]() {
        // Selection/eligibility only. Product rolls belong to make_craft below.
        scoped_rng_restore restore_rng;
        you.invalidate_crafting_inventory();
        if( !you.get_group_available_recipes().contains( &*id ) ) {
            error = fp3d_ui::text( "This recipe is no longer available in the classic crafting menu. Refresh Crafting.", "此配方已不在原版当前可用配方中，请刷新制作页。" );
            return false;
        }
        if( !confirm_crafting_recipe( you, *id, batch_size, !realtime ) ||
            !crafting_allowed( you, *id ) ) {
            error = fp3d_ui::text( "Crafting requirements weren't met, or confirmation was canceled.", "原版制作条件未通过，或确认已取消。" );
            return false;
        }
        return true;
    };
    const auto origin = you.pos_abs();
    // A guest request can arrive while the host has its own live menu open.
    // Never display the guest's ingredient dialog on the host's screen.
    const bool interactive = realtime && !realtime::craft_choices::current( you ) &&
                             &you == &get_avatar() && realtime::live_menu_active();
    const auto attempt = [&]() {
        if( you.is_dead_state() || you.activity || you.pos_abs() != origin ||
            ( interactive && realtime::modal_input_interrupted() ) || !eligible() ) {
            return false;
        }
        uistate.read_recipes.insert( id );
        if( realtime && recraft && you.last_craft->matches( you, *id, batch_size ) ) {
            // Preserve cached components only for this exact character and recipe.
            // A copy keeps an interrupted selection from mutating the last command.
            craft_command draft = *you.last_craft;
            draft.execute( position );
            if( you.activity ) {
                *you.last_craft = std::move( draft );
            }
        } else if( realtime && repeat ) {
            you.make_all_craft( id, batch_size, position );
        } else {
            you.make_craft( id, batch_size, position );
        }
        return static_cast<bool>( you.activity );
    };
    const bool started = interactive ? realtime::craft_choices::run( you, attempt,
    []( uilist &menu ) {
        menu.query();
        return realtime::modal_input_interrupted() ? -1 : menu.ret;
    } ) : attempt();
    if( !started && error.empty() ) {
        error = realtime ?
                fp3d_ui::text( "Crafting didn't start. Check material and tool choices and the placement location.",
                               "制作未开始，请检查材料选项、工具和摆放位置。" ) :
                fp3d_ui::text( "Crafting didn't start. Material selection or confirmation may have been canceled.", "制作未开始，材料选择或原版确认可能已取消。" );
    }
    return started;
}

}
#endif
