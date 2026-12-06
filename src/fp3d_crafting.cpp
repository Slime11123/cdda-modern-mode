#include "fp3d_ui_language.h"
#include "fp3d_crafting.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <utility>
#include "avatar.h"
#include "calendar.h"
#include "crafting.h"
#include "color.h"
#include "crafting_gui.h"
#include "uistate.h"
#include "scoped_rng.h"
#include "rng.h"
#include "itype.h"
#include "inventory.h"
#include "output.h"
#include "recipe.h"
#include "recipe_dictionary.h"
#include "requirements.h"
#include "skill.h"
#include "translations.h"
namespace fp3d_crafting
{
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
        // result_name() constructs a random item variant. Read type metadata
        // instead so opening the catalogue does not consume gameplay RNG.
        const std::string name = !rec->name_.empty() ? rec->name_.translated() :
                                 rec->result()->nname( 1 );
        result.push_back( { rec->ident(), rec->result(), rec->variant(), remove_color_tags( name ),
                            rec->skill_used.is_null() ? fp3d_ui::text( "No primary skill", "无主技能" ) : rec->skill_used->name(),
                            rec->get_difficulty( you ), rec->category,
                            rec->category.str().empty() || rec->category.str() == "CC_*" ? fp3d_ui::text( "Uncategorized", "未分类" ) :
                            _( rec->category.str().substr( 3 ) ) } );
    }
    std::sort( result.begin(), result.end(), []( const auto & a, const auto & b ) {
        return a.name < b.name || ( a.name == b.name && a.id.str() < b.id.str() );
    } );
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
    return id->description.translated() + "\n" +
           id->simple_requirements().list_all();
}
std::string details( const recipe_id &id, const avatar &crafter, int batch_size )
{
    if( !id.is_valid() || batch_size < 1 || batch_size > 50 ) {
        return {};
    }
    scoped_rng_restore restore_rng;
    std::string result = ( batch_size == 1 ? fp3d_ui::text( "Single Batch", "单批" ) : std::to_string( batch_size ) + fp3d_ui::text( " batches", "批" ) ) +
                         std::string( fp3d_ui::text( "Estimated time: ", "预计耗时：" ) ) + to_string( time_duration::from_moves(
                                 crafter.expected_time_to_craft( *id, batch_size ) ) ) + "\n";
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
    if( !materials ) {
        const auto needed = id->simple_requirements() * static_cast<unsigned>( batch_size );
        needed.can_make_with_inventory( available, filter, 1, craft_flags::start_only );
        const std::string missing = needed.list_missing();
        result += missing.empty() ? fp3d_ui::text( "Available items can't satisfy the required combination of materials.\n", "现有物品无法同时满足所需材料组合。\n" ) :
                  fp3d_ui::text( "Still needed:\n", "当前缺少：\n" ) + missing;
    }
    if( deduped.is_too_complex() ) {
        result += fp3d_ui::text( "Complex combinations still require confirmation in the classic menu.\n", "复杂材料组合仍需原版确认。\n" );
    }
    // The native crafting menu colorizes each alternative using the
    // current inventory. Keep its color tags and reuse that same logic.
    std::string requirements = id->description.translated() + "\n";
    constexpr int preview_width = 76;
    for( const std::string &line : id->simple_requirements().get_folded_tools_list(
             preview_width, c_light_gray, available, batch_size ) ) {
        requirements += line + "\n";
    }
    for( const std::string &line : id->simple_requirements().get_folded_components_list(
             preview_width, c_light_gray, available, filter, batch_size ) ) {
        requirements += line + "\n";
    }
    return result + "\n" + requirements;
}

bool start( avatar &you, const recipe_id &id, int batch_size, std::string &error,
            std::optional<tripoint_bub_ms> position )
{
    error.clear();
    if( you.is_dead_state() || you.activity || !id.is_valid() || batch_size < 1 || batch_size > 50 ||
        id->obsolete || id->is_nested() ) {
        error = fp3d_ui::text( "The recipe, batch size, or character state is invalid. Refresh Crafting.", "配方、批量或人物状态无效，请刷新制作页。" );
        return false;
    }
    {
        // Selection/eligibility only. Product rolls belong to make_craft below.
        scoped_rng_restore restore_rng;
        you.invalidate_crafting_inventory();
        if( !you.get_group_available_recipes().contains( &*id ) ) {
            error = fp3d_ui::text( "This recipe is no longer available in the classic crafting menu. Refresh Crafting.", "此配方已不在原版当前可用配方中，请刷新制作页。" );
            return false;
        }
        if( !confirm_crafting_recipe( you, *id, batch_size ) || !crafting_allowed( you, *id ) ) {
            error = fp3d_ui::text( "Crafting requirements weren't met, or confirmation was canceled.", "原版制作条件未通过，或确认已取消。" );
            return false;
        }
    }
    uistate.read_recipes.insert( id );
    you.make_craft( id, batch_size, position );
    if( !you.activity ) {
        error = fp3d_ui::text( "Crafting didn't start. Material selection or confirmation may have been canceled.", "制作未开始，材料选择或原版确认可能已取消。" );
        return false;
    }
    return true;
}

}
#endif
