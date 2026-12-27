#include "mod_manager.h" // IWYU pragma: associated

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <exception>
#include <map>
#include <memory>
#include <queue>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "color.h"
#include "debug.h"
#include "dependency_tree.h"
#include "output.h"
#include "string_formatter.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <SDL3_image/SDL_image.h>

#include "cata_imgui.h"
#include "cata_scope_helpers.h"
#include "catacharset.h"
#include "filesystem.h"
#include "fp3d_ui_language.h"
#include "imgui/imgui.h"
#include "imgui/imgui_stdlib.h"
#include "input_context.h"
#include "sdltiles.h"
#include "ui_manager.h"
#include "world_panel_style.h"
#include "worldfactory.h"

extern std::unique_ptr<cataimgui::client> imclient;
#endif

mod_ui::mod_ui( mod_manager &mman )
    : active_manager( mman )
    , mm_tree( active_manager.get_tree() )
{
}

std::string mod_ui::get_information( const MOD_INFORMATION *mod )
{
    if( mod == nullptr ) {
        return "";
    }

    std::string info;

    if( !mod->authors.empty() ) {
        info += colorize( n_gettext( "Author", "Authors", mod->authors.size() ),
                          c_light_blue ) + ": " + enumerate_as_string( mod->authors );
        if( mod->maintainers.empty() ) {
            info += "\n";
        } else {
            info += "  ";
        }
    }

    if( !mod->maintainers.empty() ) {
        info += colorize( n_gettext( "Maintainer", "Maintainers", mod->maintainers.size() ),
                          c_light_blue ) + u8":\u00a0"/*non-breaking space*/ + enumerate_as_string( mod->maintainers ) + "\n";
    }

    if( !mod->dependencies.empty() ) {
        const auto &deps = mod->dependencies;
        std::string str = enumerate_as_string( deps.begin(), deps.end(), [&]( const mod_id & e ) {
            if( e.is_valid() ) {
                return string_format( "[%s]", e->name() );
            } else {
                return string_format( "[<color_red>%s</color>]", e.c_str() );
            }
        } );
        info += colorize( n_gettext( "Dependency", "Dependencies", deps.size() ),
                          c_light_blue ) + ": " + str + "\n";
    }

    if( !mod->version.empty() ) {
        info += colorize( _( "Mod version" ), c_light_blue ) + ": " + mod->version + "\n";
    }

    if( !mod->description.empty() ) {
        info += mod->description + "\n";
    }

    std::string note = !mm_tree.is_available( mod->ident ) ? mm_tree.get_node(
                           mod->ident )->s_errors() : "";
    if( !note.empty() ) {
        info += colorize( note, c_red );
    }

    return info;
}

bool mod_ui::confirm_mod_compatibility( const mod_id &checked_mod,
                                        const std::vector<mod_id> &active_list )
{
    for( mod_id some_active_mod : active_list ) {
        for( mod_id conflict_mod_id : some_active_mod->conflicts ) {
            if( conflict_mod_id == checked_mod ) {
                return false;
            }
        }
    }
    return true;
}

void mod_ui::try_add( const mod_id &mod_to_add,
                      std::vector<mod_id> &active_list )
{
    if( std::find( active_list.begin(), active_list.end(), mod_to_add ) != active_list.end() ) {
        // The same mod can not be added twice. That makes no sense.
        return;
    }
    if( !mod_to_add.is_valid() ) {
        debugmsg( "Unable to load mod \"%s\".", mod_to_add.c_str() );
        return;
    }
    if( !confirm_mod_compatibility( mod_to_add, active_list ) ) {
        popup( _( "Unable to add %s.  It is incompatible with a currently active mod." ),
               mod_to_add->name() );
        return;
    }

    const MOD_INFORMATION &mod = *mod_to_add;
    bool errs;
    try {
        dependency_node *checknode = mm_tree.get_node( mod.ident );
        if( !checknode ) {
            return;
        }
        errs = checknode->has_errors();
    } catch( std::exception & ) {
        errs = true;
    }

    if( errs ) {
        // cannot add, something wrong!
        return;
    }
    // get dependencies of selection in the order that they would appear from the top of the active list
    std::vector<mod_id> dependencies = mm_tree.get_dependencies_of_X_as_strings( mod.ident );

    // check to see if mod is a core, and if so check to see if there is already a core in the mod list
    if( mod.core ) {
        //  (more than 0 active elements) && (active[0] is a CORE) && active[0] is not the add candidate
        if( !active_list.empty() && active_list[0]->core && active_list[0] != mod_to_add ) {
            // remove existing core
            try_rem( 0, active_list );
        }

        // add to start of active_list if it doesn't already exist in it
        active_list.insert( active_list.begin(), mod_to_add );
    } else {
        // now check dependencies and add them as necessary
        std::vector<mod_id> mods_to_add;
        bool new_core = false;
        for( auto &i : dependencies ) {
            if( std::find( active_list.begin(), active_list.end(), i ) == active_list.end() ) {
                if( i->core ) {
                    mods_to_add.insert( mods_to_add.begin(), i );
                    new_core = true;
                } else {
                    mods_to_add.push_back( i );
                }
            }
        }

        if( new_core && !active_list.empty() ) {
            try_rem( 0, active_list );
            active_list.insert( active_list.begin(), mods_to_add[0] );
            mods_to_add.erase( mods_to_add.begin() );
        }
        // now add the rest of the dependencies serially to the end
        for( auto &i : mods_to_add ) {
            active_list.push_back( i );
        }
        // and finally add the one we are trying to add!
        active_list.push_back( mod.ident );
    }
}

void mod_ui::try_rem( size_t selection, std::vector<mod_id> &active_list )
{
    // first make sure that what we are looking for exists in the list
    if( selection >= active_list.size() ) {
        // trying to access an out of bounds value! quit early
        return;
    }
    const mod_id sel_string = active_list[selection];

    const MOD_INFORMATION &mod = *active_list[selection];

    std::vector<mod_id> dependents = mm_tree.get_dependents_of_X_as_strings( mod.ident );

    // search through the rest of the active list for mods that depend on this one
    for( auto &i : dependents ) {
        auto rem = std::find( active_list.begin(), active_list.end(), i );
        if( rem != active_list.end() ) {
            active_list.erase( rem );
        }
    }
    std::vector<mod_id>::iterator rem = std::find( active_list.begin(), active_list.end(),
                                        sel_string );
    if( rem != active_list.end() ) {
        active_list.erase( rem );
    }
}

void mod_ui::try_shift( char direction, size_t &selection, std::vector<mod_id> &active_list )
{
    // error catch for out of bounds
    if( selection >= active_list.size() ) {
        return;
    }

    // eliminates 'uninitialized variable' warning
    size_t newsel = 0;
    size_t oldsel = 0;
    int selshift = 0;

    // shift up (towards 0)
    if( direction == '-' && can_shift_up( selection, active_list ) ) {
        // see if the mod at selection-1 is a) a core, or b) is depended on by this mod
        newsel = selection - 1;
        oldsel = selection;

        selshift = -1;
    }
    // shift down (towards active_list.size()-1)
    else if( direction == '+' && can_shift_down( selection, active_list ) ) {
        newsel = selection;
        oldsel = selection + 1;

        selshift = +1;
    } else {
        return;
    }

    mod_id modstring = active_list[newsel];
    mod_id selstring = active_list[oldsel];

    // we can shift!
    // switch values!
    active_list[newsel] = selstring;
    active_list[oldsel] = modstring;

    selection += selshift;
}

bool mod_ui::can_shift_up( size_t selection, const std::vector<mod_id> &active_list )
{
    // error catch for out of bounds
    if( selection >= active_list.size() ) {
        return false;
    }
    // dependencies of this active element
    std::vector<mod_id> dependencies = mm_tree.get_dependencies_of_X_as_strings(
                                           active_list[selection] );

    // figure out if we can move up!
    if( selection == 0 ) {
        // can't move up, don't bother trying
        return false;
    }
    // see if the mod at selection-1 is a) a core, or b) is depended on by this mod
    int newsel = selection - 1;

    mod_id newsel_id = active_list[newsel];
    bool newsel_is_dependency =
        std::find( dependencies.begin(), dependencies.end(), newsel_id ) != dependencies.end();

    return !newsel_id->core && !newsel_is_dependency;
}

bool mod_ui::can_shift_down( size_t selection, const std::vector<mod_id> &active_list )
{
    // error catch for out of bounds
    if( selection >= active_list.size() ) {
        return false;
    }
    std::vector<mod_id> dependents = mm_tree.get_dependents_of_X_as_strings(
                                         active_list[selection] );

    // figure out if we can move down!
    if( selection == active_list.size() - 1 ) {
        // can't move down, don't bother trying
        return false;
    }
    int newsel = selection;
    int oldsel = selection + 1;

    mod_id modstring = active_list[newsel];
    mod_id selstring = active_list[oldsel];
    bool sel_is_dependency =
        std::find( dependents.begin(), dependents.end(), selstring ) != dependents.end();

    return !modstring->core && !sel_is_dependency;
}

#if defined(TILES) && defined(ENABLE_FP3D)
namespace
{

ImVec4 rgb_to_vec4( world_panel_style::rgb c, float a = 1.f )
{
    return { c.r / 255.f, c.g / 255.f, c.b / 255.f, a };
}

ImU32 col32( unsigned char r, unsigned char g, unsigned char b, unsigned char a = 255 )
{
    return IM_COL32( r, g, b, a );
}

ImU32 rgb_to_u32( world_panel_style::rgb c, unsigned char a = 255 )
{
    return IM_COL32( c.r, c.g, c.b, a );
}

// Harmonized gray-gold palette built on world_panel_style tokens
constexpr world_panel_style::rgb col_panel_bg     = world_panel_style::surface;      // #1d1f22
constexpr world_panel_style::rgb col_list_bg      = world_panel_style::inset;        // #141618
constexpr world_panel_style::rgb col_border       = world_panel_style::divider;      // #4d4a44
constexpr world_panel_style::rgb col_hover        = world_panel_style::selected;     // #2a2c2f
constexpr world_panel_style::rgb col_accent       = world_panel_style::accent;       // #e0b15f
constexpr world_panel_style::rgb col_primary      = world_panel_style::primary;      // #694c2a
constexpr world_panel_style::rgb col_primary_hov  = world_panel_style::primary_hover;// #866032
constexpr world_panel_style::rgb col_primary_act  { 152, 110, 56 };
constexpr world_panel_style::rgb col_gold_dim     { 168, 134, 74 };
constexpr world_panel_style::rgb col_sec_btn      { 46, 44, 39 };
constexpr world_panel_style::rgb col_sec_btn_hov  { 64, 58, 46 };
constexpr world_panel_style::rgb col_sec_btn_act  { 78, 69, 51 };
constexpr world_panel_style::rgb col_sel_gold_bg  { 66, 58, 39 };
constexpr world_panel_style::rgb col_sel_gold_hov { 79, 69, 45 };
constexpr world_panel_style::rgb col_text_main    { 235, 232, 224 };
constexpr world_panel_style::rgb col_text_muted   { 172, 168, 158 };
constexpr world_panel_style::rgb col_text_dim     { 126, 123, 115 };
constexpr world_panel_style::rgb col_warn_amber   { 232, 179, 57 };
constexpr world_panel_style::rgb col_warn_red     { 222, 92, 82 };
constexpr world_panel_style::rgb col_ok_sage      { 158, 189, 132 };
constexpr world_panel_style::rgb col_slate_blue   { 138, 166, 194 };
constexpr world_panel_style::rgb col_rose_muted   { 196, 128, 122 };

std::string mod_category_key( const MOD_INFORMATION &mod )
{
    const auto &cats = get_mod_list_categories();
    if( mod.category.first >= 0 && static_cast<size_t>( mod.category.first ) < cats.size() ) {
        return cats[mod.category.first].first;
    }
    return {};
}

std::string mod_category_label( const MOD_INFORMATION &mod )
{
    if( mod.obsolete ) {
        return fp3d_ui::text( "Obsolete", "已废弃" );
    }
    const std::string translated = mod.category.second.translated();
    if( !translated.empty() ) {
        return translated;
    }
    return fp3d_ui::text( "Uncategorized", "未分类" );
}

std::string mod_tab_id( const MOD_INFORMATION &mod )
{
    const std::map<std::string, std::string> &cat_tab_map = get_mod_list_cat_tab();
    const auto iter = cat_tab_map.find( mod_category_key( mod ) );
    if( iter != cat_tab_map.end() ) {
        return iter->second;
    }
    return "tab_default";
}

std::string mod_display_name( const mod_id &id )
{
    if( id.is_valid() ) {
        return remove_color_tags( id->name() );
    }
    return id.str();
}

std::string join_strings( const std::vector<std::string> &items, const char *sep = ", " )
{
    std::string out;
    for( size_t i = 0; i < items.size(); ++i ) {
        if( i > 0 ) {
            out += sep;
        }
        out += items[i];
    }
    return out;
}

std::string join_set( const std::set<std::string> &items, const char *sep = ", " )
{
    std::string out;
    bool first = true;
    for( const std::string &item : items ) {
        if( !first ) {
            out += sep;
        }
        out += item;
        first = false;
    }
    return out;
}

// Vector icons drawn directly via ImDrawList so they stay sharp on every font/DPI.
void draw_icon_search( ImDrawList *draw, ImVec2 center, float radius, ImU32 color )
{
    const ImVec2 c( center.x - radius * 0.16f, center.y - radius * 0.16f );
    const float r = radius * 0.62f;
    draw->AddCircle( c, r, color, 16, 1.8f );
    draw->AddLine( { c.x + r * 0.72f, c.y + r * 0.72f },
                   { center.x + radius * 0.85f, center.y + radius * 0.85f },
                   color, 2.0f );
}

void draw_icon_star( ImDrawList *draw, ImVec2 center, float r, ImU32 fill, ImU32 outline )
{
    std::array<ImVec2, 10> pts;
    const float pi = 3.14159265f;
    for( int i = 0; i < 10; ++i ) {
        const float angle = -pi * 0.5f + i * ( pi / 5.f );
        const float rad = ( i % 2 == 0 ) ? r : r * 0.44f;
        pts[i] = { center.x + std::cos( angle ) * rad, center.y + std::sin( angle ) * rad };
    }
    draw->AddConvexPolyFilled( pts.data(), static_cast<int>( pts.size() ), fill );
    // Simple crisp outline
    for( size_t i = 0; i < pts.size(); ++i ) {
        draw->AddLine( pts[i], pts[( i + 1 ) % pts.size()], outline, 1.0f );
    }
}

void draw_icon_warning( ImDrawList *draw, ImVec2 center, float r, ImU32 fill, ImU32 glyph )
{
    const ImVec2 top( center.x, center.y - r * 0.88f );
    const ImVec2 bl( center.x - r * 0.92f, center.y + r * 0.78f );
    const ImVec2 br( center.x + r * 0.92f, center.y + r * 0.78f );
    draw->AddTriangleFilled( top, bl, br, fill );
    draw->AddLine( { center.x, center.y - r * 0.25f },
                   { center.x, center.y + r * 0.24f }, glyph, 1.8f );
    draw->AddCircleFilled( { center.x, center.y + r * 0.50f }, std::max( 1.1f, r * 0.14f ), glyph );
}

void draw_icon_mod_badge( ImDrawList *draw, ImVec2 center, float r, const MOD_INFORMATION *mod )
{
    if( mod == nullptr ) {
        draw->AddCircle( center, r * 0.72f, rgb_to_u32( col_warn_red ), 12, 1.6f );
        draw->AddLine( { center.x - r * 0.35f, center.y - r * 0.35f },
                       { center.x + r * 0.35f, center.y + r * 0.35f },
                       rgb_to_u32( col_warn_red ), 1.6f );
        return;
    }
    if( mod->core ) {
        draw_icon_star( draw, center, r * 0.96f, rgb_to_u32( col_accent ),
                        col32( 95, 68, 28, 255 ) );
        return;
    }
    const std::string tab = mod_tab_id( *mod );
    if( tab == "tab_blacklist" ) {
        const ImU32 c = rgb_to_u32( col_rose_muted );
        draw->AddCircle( center, r * 0.72f, c, 14, 1.6f );
        draw->AddLine( { center.x - r * 0.48f, center.y + r * 0.48f },
                       { center.x + r * 0.48f, center.y - r * 0.48f }, c, 1.6f );
        return;
    }
    if( tab == "tab_balance" ) {
        const ImU32 c = rgb_to_u32( col_slate_blue );
        draw->AddLine( { center.x - r * 0.72f, center.y - r * 0.34f },
                       { center.x + r * 0.72f, center.y - r * 0.34f }, c, 1.4f );
        draw->AddLine( { center.x - r * 0.72f, center.y + r * 0.34f },
                       { center.x + r * 0.72f, center.y + r * 0.34f }, c, 1.4f );
        draw->AddCircleFilled( { center.x - r * 0.25f, center.y - r * 0.34f }, r * 0.24f, c );
        draw->AddCircleFilled( { center.x + r * 0.28f, center.y + r * 0.34f }, r * 0.24f, c );
        return;
    }
    const std::string cat = mod_category_key( *mod );
    ImU32 fill = col32( 212, 206, 192, 235 );
    if( cat == "total_conversion" ) {
        fill = rgb_to_u32( col_accent, 235 );
    } else if( cat == "magical" ) {
        fill = col32( 194, 168, 218, 235 );
    } else if( cat == "creatures" ) {
        fill = col32( 176, 196, 146, 235 );
    } else if( cat == "buildings" || cat == "vehicles" ) {
        fill = col32( 172, 186, 196, 235 );
    } else if( cat == "graphical" || cat == "accessibility" ) {
        fill = col32( 186, 180, 168, 225 );
    }
    // Crisp rotated diamond / module glyph
    const ImVec2 p0( center.x, center.y - r * 0.78f );
    const ImVec2 p1( center.x + r * 0.72f, center.y );
    const ImVec2 p2( center.x, center.y + r * 0.78f );
    const ImVec2 p3( center.x - r * 0.72f, center.y );
    draw->AddQuadFilled( p0, p1, p2, p3, col32( fill & 0xFF, ( fill >> 8 ) & 0xFF,
                         ( fill >> 16 ) & 0xFF, 60 ) );
    draw->AddQuad( p0, p1, p2, p3, fill, 1.5f );
    draw->AddCircleFilled( center, r * 0.20f, fill );
}

void draw_icon_close_x( ImDrawList *draw, ImVec2 center, float half, ImU32 color )
{
    draw->AddLine( { center.x - half, center.y - half },
                   { center.x + half, center.y + half }, color, 2.1f );
    draw->AddLine( { center.x + half, center.y - half },
                   { center.x - half, center.y + half }, color, 2.1f );
}

void draw_icon_chevron( ImDrawList *draw, ImVec2 center, float half, bool up, ImU32 color )
{
    const float dy = up ? -half * 0.55f : half * 0.55f;
    const float oy = -dy;
    draw->AddLine( { center.x - half, center.y + oy }, { center.x, center.y + dy }, color, 1.8f );
    draw->AddLine( { center.x, center.y + dy }, { center.x + half, center.y + oy }, color, 1.8f );
}

float calc_button_width( const char *label, float min_w, float pad_x = 26.f )
{
    return std::max( min_w, ImGui::CalcTextSize( label ).x + pad_x );
}

bool draw_styled_button( const char *label, const ImVec2 &size, bool primary_style, bool enabled = true )
{
    if( !enabled ) {
        ImGui::BeginDisabled();
    }
    if( primary_style ) {
        ImGui::PushStyleColor( ImGuiCol_Button, rgb_to_vec4( col_primary ) );
        ImGui::PushStyleColor( ImGuiCol_ButtonHovered, rgb_to_vec4( col_primary_hov ) );
        ImGui::PushStyleColor( ImGuiCol_ButtonActive, rgb_to_vec4( col_primary_act ) );
        ImGui::PushStyleColor( ImGuiCol_Border, rgb_to_vec4( col_gold_dim ) );
        ImGui::PushStyleColor( ImGuiCol_Text, ImVec4( 0.98f, 0.95f, 0.87f, 1.f ) );
    } else {
        ImGui::PushStyleColor( ImGuiCol_Button, rgb_to_vec4( col_sec_btn ) );
        ImGui::PushStyleColor( ImGuiCol_ButtonHovered, rgb_to_vec4( col_sec_btn_hov ) );
        ImGui::PushStyleColor( ImGuiCol_ButtonActive, rgb_to_vec4( col_sec_btn_act ) );
        ImGui::PushStyleColor( ImGuiCol_Border, rgb_to_vec4( col_border ) );
        ImGui::PushStyleColor( ImGuiCol_Text, rgb_to_vec4( col_text_main ) );
    }
    const bool clicked = ImGui::Button( label, size );
    const bool hovered = ImGui::IsItemHovered();
    if( hovered && enabled ) {
        const ImVec2 bmin = ImGui::GetItemRectMin();
        const ImVec2 bmax = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddRect( bmin, bmax, rgb_to_u32( col_accent, 210 ),
                                             ImGui::GetStyle().FrameRounding, 0, 1.0f );
    }
    ImGui::PopStyleColor( 5 );
    if( !enabled ) {
        ImGui::EndDisabled();
    }
    return clicked;
}

std::string truncate_to_width( const std::string &text, float max_width )
{
    if( max_width <= 8.f || ImGui::CalcTextSize( text.c_str() ).x <= max_width ) {
        return text;
    }
    const std::string ellipsis = "...";
    const float ellipsis_w = ImGui::CalcTextSize( ellipsis.c_str() ).x;
    if( ellipsis_w >= max_width ) {
        return ellipsis;
    }
    // Truncate on UTF-8 codepoint boundaries
    std::string out;
    out.reserve( text.size() );
    size_t i = 0;
    while( i < text.size() ) {
        size_t len = 1;
        const unsigned char c = static_cast<unsigned char>( text[i] );
        if( ( c & 0xE0 ) == 0xC0 ) {
            len = 2;
        } else if( ( c & 0xF0 ) == 0xE0 ) {
            len = 3;
        } else if( ( c & 0xF8 ) == 0xF0 ) {
            len = 4;
        }
        if( i + len > text.size() ) {
            break;
        }
        const std::string candidate = out + text.substr( i, len );
        if( ImGui::CalcTextSize( candidate.c_str() ).x + ellipsis_w > max_width ) {
            break;
        }
        out = candidate;
        i += len;
    }
    return out + ellipsis;
}

bool contains_mod( const std::vector<mod_id> &list, const mod_id &target )
{
    return std::find( list.begin(), list.end(), target ) != list.end();
}

struct banner_entry {
    SDL_Texture_Ptr tex;
    int w = 0;
    int h = 0;
    bool attempted = false;
};

struct status_toast {
    std::string text;
    ImVec4 color{ 0.88f, 0.70f, 0.37f, 1.f };
    std::chrono::steady_clock::time_point expires{};
};

class rim_mod_manager_window : public cataimgui::window
{
    public:
        enum class result_state {
            running,
            applied,
            canceled
        };

        result_state result = result_state::running;
        std::vector<mod_id> draft_active;

        rim_mod_manager_window( mod_ui &ui_ref, const std::vector<mod_id> &initial_mods,
                                bool read_only_mode, bool with_tabs_mode )
            : cataimgui::window( "##cdda-mod-manager",
                                 ImGuiWindowFlags_NoTitleBar |
                                 ImGuiWindowFlags_NoResize |
                                 ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoCollapse |
                                 ImGuiWindowFlags_NoScrollbar |
                                 ImGuiWindowFlags_NoScrollWithMouse |
                                 ImGuiWindowFlags_NoSavedSettings ),
              mman_ui( ui_ref ),
              read_only( read_only_mode ),
              with_tabs( with_tabs_mode ),
              initial_active( initial_mods ),
              draft_active( initial_mods ) {
            if( !read_only ) {
                // Normalize initial list order / dependencies on a draft copy so Cancel never mutates the world.
                std::vector<mod_id> normalized;
                for( const mod_id &elem : draft_active ) {
                    if( elem.is_valid() && !contains_mod( normalized, elem ) ) {
                        try_add_silent( elem, normalized );
                    }
                }
                draft_active = std::move( normalized );
                all_usable = mman_ui.active_manager.get_usable_mods();
            }

            if( !draft_active.empty() ) {
                selected_id = draft_active.front();
                selected_in_active = true;
            } else if( !all_usable.empty() ) {
                selected_id = all_usable.front();
                selected_in_active = false;
            }
            refilter();
        }

        ~rim_mod_manager_window() override {
            banners.clear();
        }

        void run() {
            input_context ctxt( read_only ? "MODMANAGER_IMGUI_VIEW" : "MODMANAGER_IMGUI",
                                keyboard_mode::keycode );
            // ANY_INPUT alone discards unbound mouse events and restarts the
            // timeout for each movement, starving hover and drag redraws.
            for( const char *act : { "QUIT", "CONFIRM", "UP", "DOWN", "COORDINATE", "ANY_INPUT" } ) {
                ctxt.register_action( act );
            }
            if( !read_only ) {
                ctxt.register_action( "LEFT" );
                ctxt.register_action( "RIGHT" );
            }
            auto &trickle = ImGui::GetIO().ConfigInputTrickleEventQueue;
            restore_on_out_of_scope restore_trickle( trickle );
            trickle = true;
            while( get_is_open() && result == result_state::running ) {
                ui_manager::redraw();
                if( !get_is_open() || result != result_state::running ) {
                    break;
                }
                handle_key_action( ctxt.handle_input( 16 ) );
            }
        }

        void handle_key_action( const std::string &action ) {
            if( action == "QUIT" ) {
                if( ImGui::GetIO().WantTextInput ) {
                    return;
                }
                result = result_state::canceled;
                is_open = false;
                return;
            }
            if( ImGui::GetIO().WantTextInput ) {
                return;
            }
            if( action == "UP" || action == "DOWN" ) {
                move_selection( action == "UP" ? -1 : 1 );
            } else if( !read_only && ( action == "LEFT" || action == "RIGHT" ) ) {
                const bool go_active = ( action == "RIGHT" );
                if( go_active != selected_in_active ) {
                    selected_in_active = go_active;
                    const auto &list = selected_in_active ? filtered_active : filtered_inactive;
                    if( !list.empty() ) {
                        selected_id = list.front();
                        scroll_to_selected = true;
                    }
                }
            } else if( !read_only && action == "CONFIRM" ) {
                if( ImGui::IsWindowFocused( ImGuiFocusedFlags_AnyWindow ) &&
                    ImGui::GetIO().WantTextInput ) {
                    return;
                }
                if( !selected_id.is_empty() && !first_input_pending ) {
                    if( selected_in_active ) {
                        disable_mod( selected_id );
                    } else {
                        enable_mod( selected_id );
                    }
                }
            }
        }

        void draw() override {
            if( !is_open ) {
                return;
            }
            // Dim backdrop so the gray-gold modal pops cleanly above the main menu / world screen.
            if( const ImGuiViewport *vp = ImGui::GetMainViewport() ) {
                ImGui::GetBackgroundDrawList()->AddRectFilled(
                    vp->Pos, { vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y },
                    col32( 8, 9, 11, 150 ) );
            }

            ImGui::PushStyleColor( ImGuiCol_WindowBg, rgb_to_vec4( col_panel_bg ) );
            ImGui::PushStyleColor( ImGuiCol_ChildBg, rgb_to_vec4( col_panel_bg ) );
            ImGui::PushStyleColor( ImGuiCol_PopupBg, rgb_to_vec4( { 27, 29, 32 } ) );
            ImGui::PushStyleColor( ImGuiCol_Border, rgb_to_vec4( col_border ) );
            ImGui::PushStyleColor( ImGuiCol_BorderShadow, ImVec4( 0.f, 0.f, 0.f, 0.f ) );
            ImGui::PushStyleColor( ImGuiCol_Text, rgb_to_vec4( col_text_main ) );
            ImGui::PushStyleColor( ImGuiCol_TextDisabled, rgb_to_vec4( col_text_dim ) );
            ImGui::PushStyleColor( ImGuiCol_Separator, rgb_to_vec4( col_border ) );
            ImGui::PushStyleColor( ImGuiCol_FrameBg, rgb_to_vec4( col_list_bg ) );
            ImGui::PushStyleColor( ImGuiCol_FrameBgHovered, rgb_to_vec4( col_hover ) );
            ImGui::PushStyleColor( ImGuiCol_FrameBgActive, rgb_to_vec4( { 36, 38, 41 } ) );
            ImGui::PushStyleColor( ImGuiCol_Button, rgb_to_vec4( col_sec_btn ) );
            ImGui::PushStyleColor( ImGuiCol_ButtonHovered, rgb_to_vec4( col_sec_btn_hov ) );
            ImGui::PushStyleColor( ImGuiCol_ButtonActive, rgb_to_vec4( col_sec_btn_act ) );
            ImGui::PushStyleColor( ImGuiCol_Header, rgb_to_vec4( col_sel_gold_bg ) );
            ImGui::PushStyleColor( ImGuiCol_HeaderHovered, rgb_to_vec4( col_sel_gold_hov ) );
            ImGui::PushStyleColor( ImGuiCol_HeaderActive, rgb_to_vec4( col_sel_gold_bg ) );
            ImGui::PushStyleColor( ImGuiCol_ScrollbarBg, rgb_to_vec4( { 18, 20, 22 }, 0.90f ) );
            ImGui::PushStyleColor( ImGuiCol_ScrollbarGrab, rgb_to_vec4( { 96, 92, 83 } ) );
            ImGui::PushStyleColor( ImGuiCol_ScrollbarGrabHovered, rgb_to_vec4( { 142, 125, 92 } ) );
            ImGui::PushStyleColor( ImGuiCol_ScrollbarGrabActive, rgb_to_vec4( col_accent ) );
            ImGui::PushStyleColor( ImGuiCol_NavCursor, rgb_to_vec4( col_accent ) );
            ImGui::PushStyleColor( ImGuiCol_TextSelectedBg, rgb_to_vec4( col_primary, 0.72f ) );

            ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 16.f, 14.f ) );
            ImGui::PushStyleVar( ImGuiStyleVar_WindowRounding, 3.f );
            ImGui::PushStyleVar( ImGuiStyleVar_WindowBorderSize, 1.f );
            ImGui::PushStyleVar( ImGuiStyleVar_ChildRounding, 2.f );
            ImGui::PushStyleVar( ImGuiStyleVar_ChildBorderSize, 1.f );
            ImGui::PushStyleVar( ImGuiStyleVar_FrameRounding, 2.f );
            ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 1.f );
            ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2( 9.f, 5.f ) );
            ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2( 8.f, 6.f ) );
            ImGui::PushStyleVar( ImGuiStyleVar_ScrollbarSize, 10.f );
            ImGui::PushStyleVar( ImGuiStyleVar_ScrollbarRounding, 4.f );

            cataimgui::window::draw();

            ImGui::PopStyleVar( 11 );
            ImGui::PopStyleColor( 23 );

            if( !is_open && result == result_state::running ) {
                result = result_state::canceled;
            }
        }

    private:
        mod_ui &mman_ui;
        const bool read_only;
        const bool with_tabs;
        std::vector<mod_id> initial_active;
        std::vector<mod_id> all_usable;
        std::vector<mod_id> filtered_inactive;
        std::vector<mod_id> filtered_active;
        size_t list_revision = 0;
        std::string search_query;
        int active_tab = 0; // 0 = All, 1+ = get_mod_list_tabs()
        mod_id selected_id;
        bool selected_in_active = false;
        bool scroll_to_selected = false;
        bool focus_search = false;
        bool drag_active = false;
        bool drag_from_active = false;
        bool first_input_pending = true;
        int rendered_frames = 0;
        mod_id drag_mod_id;
        status_toast toast;
        std::map<mod_id, banner_entry> banners;

        cataimgui::bounds get_bounds() override {
            const ImGuiViewport *vp = ImGui::GetMainViewport();
            const ImVec2 sz = vp->Size;
            const float w = std::max( 740.f, std::min( 1440.f, sz.x * 0.89f ) );
            const float h = std::max( 520.f, std::min( 880.f, sz.y * 0.87f ) );
            return { -1.f, -1.f, w, h };
        }

        void set_toast( const std::string &msg, world_panel_style::rgb c = col_accent ) {
            toast.text = msg;
            toast.color = rgb_to_vec4( c );
            toast.expires = std::chrono::steady_clock::now() + std::chrono::milliseconds( 3600 );
        }

        std::vector<mod_id> find_conflicts( const mod_id &candidate,
                                            const std::vector<mod_id> &active_list ) const {
            std::vector<mod_id> result_conflicts;
            if( !candidate.is_valid() ) {
                return result_conflicts;
            }
            for( const mod_id &act : active_list ) {
                if( act == candidate || !act.is_valid() ) {
                    continue;
                }
                bool hit = false;
                for( const mod_id &c : act->conflicts ) {
                    if( c == candidate ) {
                        hit = true;
                        break;
                    }
                }
                if( !hit ) {
                    for( const mod_id &c : candidate->conflicts ) {
                        if( c == act ) {
                            hit = true;
                            break;
                        }
                    }
                }
                if( hit && !contains_mod( result_conflicts, act ) ) {
                    result_conflicts.push_back( act );
                }
            }
            return result_conflicts;
        }

        bool has_node_errors( const mod_id &id ) const {
            if( !id.is_valid() ) {
                return true;
            }
            try {
                if( dependency_node *node = mman_ui.mm_tree.get_node( id ) ) {
                    return node->has_errors();
                }
            } catch( const std::exception & ) {
                return true;
            }
            return false;
        }

        std::string node_error_text( const mod_id &id ) const {
            if( !id.is_valid() ) {
                return fp3d_ui::text( "Mod is not installed locally.", "本地未安装此模组。" );
            }
            try {
                if( dependency_node *node = mman_ui.mm_tree.get_node( id ) ) {
                    if( node->has_errors() ) {
                        return remove_color_tags( node->s_errors() );
                    }
                }
            } catch( const std::exception & ) {
            }
            return {};
        }

        std::vector<mod_id> active_dependents_of( const mod_id &id ) const {
            std::vector<mod_id> deps_out;
            if( !id.is_valid() ) {
                return deps_out;
            }
            for( const mod_id &dep : mman_ui.mm_tree.get_dependents_of_X_as_strings( id ) ) {
                if( dep != id && contains_mod( draft_active, dep ) && !contains_mod( deps_out, dep ) ) {
                    deps_out.push_back( dep );
                }
            }
            return deps_out;
        }

        bool matches_search( const mod_id &id ) const {
            if( search_query.empty() ) {
                return true;
            }
            if( lcmatch( id.str(), search_query ) ) {
                return true;
            }
            if( !id.is_valid() ) {
                return false;
            }
            const MOD_INFORMATION &m = *id;
            if( lcmatch( remove_color_tags( m.name() ), search_query ) ) {
                return true;
            }
            if( lcmatch( mod_category_label( m ), search_query ) ) {
                return true;
            }
            if( lcmatch( remove_color_tags( m.description.translated() ), search_query ) ) {
                return true;
            }
            for( const std::string &a : m.authors ) {
                if( lcmatch( a, search_query ) ) {
                    return true;
                }
            }
            return false;
        }

        void refilter() {
            ++list_revision;
            filtered_inactive.clear();
            filtered_active.clear();
            const auto &tabs = get_mod_list_tabs();
            const std::string tab_filter = ( active_tab > 0 && static_cast<size_t>( active_tab - 1 ) < tabs.size() )
                                           ? tabs[active_tab - 1].first : std::string();

            if( !read_only ) {
                for( const mod_id &id : all_usable ) {
                    if( contains_mod( draft_active, id ) ) {
                        continue;
                    }
                    if( !tab_filter.empty() && id.is_valid() && mod_tab_id( *id ) != tab_filter ) {
                        continue;
                    }
                    if( !matches_search( id ) ) {
                        continue;
                    }
                    filtered_inactive.push_back( id );
                }
            }

            for( const mod_id &id : draft_active ) {
                if( !matches_search( id ) ) {
                    continue;
                }
                filtered_active.push_back( id );
            }
        }

        void move_selection( int delta ) {
            const auto &list = selected_in_active ? filtered_active : filtered_inactive;
            if( list.empty() ) {
                const auto &other = selected_in_active ? filtered_inactive : filtered_active;
                if( !read_only && !other.empty() ) {
                    selected_in_active = !selected_in_active;
                    selected_id = other.front();
                    scroll_to_selected = true;
                }
                return;
            }
            auto it = std::find( list.begin(), list.end(), selected_id );
            int idx = ( it == list.end() ) ? 0 : static_cast<int>( std::distance( list.begin(), it ) );
            idx = std::clamp( idx + delta, 0, static_cast<int>( list.size() ) - 1 );
            selected_id = list[idx];
            scroll_to_selected = true;
        }

        bool try_add_silent( const mod_id &id, std::vector<mod_id> &list ) {
            if( contains_mod( list, id ) || !id.is_valid() ) {
                return false;
            }
            if( !find_conflicts( id, list ).empty() ) {
                return false;
            }
            if( has_node_errors( id ) ) {
                return false;
            }
            mman_ui.try_add( id, list );
            return contains_mod( list, id );
        }

        void enable_mod( const mod_id &id ) {
            if( read_only || !id.is_valid() ) {
                return;
            }
            if( contains_mod( draft_active, id ) ) {
                selected_id = id;
                selected_in_active = true;
                return;
            }
            const auto conflicts = find_conflicts( id, draft_active );
            if( !conflicts.empty() ) {
                std::vector<std::string> names;
                for( const mod_id &c : conflicts ) {
                    names.push_back( mod_display_name( c ) );
                }
                set_toast( string_format( fp3d_ui::text( "Incompatible with: %s", "与以下已启用模组冲突：%s" ),
                                          join_strings( names ) ), col_warn_red );
                return;
            }
            if( has_node_errors( id ) ) {
                set_toast( fp3d_ui::text( "Cannot enable: missing or invalid dependencies.",
                                          "无法启用：存在缺失或异常依赖。" ), col_warn_red );
                return;
            }
            mman_ui.try_add( id, draft_active );
            selected_id = id;
            selected_in_active = contains_mod( draft_active, id );
            scroll_to_selected = true;
            refilter();
            set_toast( string_format( fp3d_ui::text( "Enabled: %s", "已启用：%s" ),
                                      mod_display_name( id ) ), col_ok_sage );
        }

        void disable_mod( const mod_id &id ) {
            if( read_only ) {
                return;
            }
            const auto it = std::find( draft_active.begin(), draft_active.end(), id );
            if( it == draft_active.end() ) {
                return;
            }
            const size_t idx = static_cast<size_t>( std::distance( draft_active.begin(), it ) );
            const auto deps = active_dependents_of( id );
            std::vector<std::string> removed_deps;
            for( const mod_id &d : deps ) {
                removed_deps.push_back( mod_display_name( d ) );
            }
            if( id.is_valid() ) {
                mman_ui.try_rem( idx, draft_active );
            } else {
                draft_active.erase( it );
            }
            selected_id = id;
            selected_in_active = false;
            scroll_to_selected = true;
            refilter();
            if( !removed_deps.empty() ) {
                set_toast( string_format( fp3d_ui::text( "Disabled %s (also disabled: %s)",
                                          "已禁用「%s」（同时移除依赖项：%s）" ),
                                          mod_display_name( id ), join_strings( removed_deps ) ),
                           col_warn_amber );
            } else {
                set_toast( string_format( fp3d_ui::text( "Disabled: %s", "已禁用：%s" ),
                                          mod_display_name( id ) ), col_text_muted );
            }
        }

        void shift_active_mod( const mod_id &id, int dir ) {
            if( read_only || dir == 0 ) {
                return;
            }
            const auto it = std::find( draft_active.begin(), draft_active.end(), id );
            if( it == draft_active.end() ) {
                return;
            }
            size_t idx = static_cast<size_t>( std::distance( draft_active.begin(), it ) );
            const char ch = ( dir < 0 ) ? '-' : '+';
            const size_t before = idx;
            mman_ui.try_shift( ch, idx, draft_active );
            if( idx != before ) {
                selected_id = id;
                selected_in_active = true;
                scroll_to_selected = true;
                refilter();
            }
        }

        void reorder_active_to( const mod_id &moving, const mod_id &target, bool insert_after ) {
            if( read_only || moving == target ) {
                return;
            }
            const auto it_from = std::find( draft_active.begin(), draft_active.end(), moving );
            const auto it_to = std::find( draft_active.begin(), draft_active.end(), target );
            if( it_from == draft_active.end() || it_to == draft_active.end() ) {
                return;
            }
            size_t from = static_cast<size_t>( std::distance( draft_active.begin(), it_from ) );
            size_t to = static_cast<size_t>( std::distance( draft_active.begin(), it_to ) );
            size_t desired = insert_after ? ( to + ( from < to ? 0 : 1 ) ) : ( to - ( from < to ? 1 : 0 ) );
            desired = std::min( desired, draft_active.size() - 1 );
            // Step via try_shift so core-first and dependency constraints are always respected.
            while( from < desired ) {
                const size_t prev = from;
                mman_ui.try_shift( '+', from, draft_active );
                if( from == prev ) {
                    break;
                }
            }
            while( from > desired ) {
                const size_t prev = from;
                mman_ui.try_shift( '-', from, draft_active );
                if( from == prev ) {
                    break;
                }
            }
            selected_id = moving;
            selected_in_active = true;
            refilter();
        }

        void auto_sort_active() {
            if( read_only || draft_active.size() <= 1 ) {
                return;
            }
            const std::vector<mod_id> items = draft_active;
            std::set<mod_id> item_set( items.begin(), items.end() );
            std::map<mod_id, int> indeg;
            std::map<mod_id, std::vector<mod_id>> adj;
            for( const mod_id &id : items ) {
                indeg[id] = 0;
            }
            for( const mod_id &id : items ) {
                if( !id.is_valid() ) {
                    continue;
                }
                std::set<mod_id> seen_deps;
                for( const mod_id &dep : mman_ui.mm_tree.get_dependencies_of_X_as_strings( id ) ) {
                    if( dep != id && item_set.count( dep ) > 0 && seen_deps.insert( dep ).second ) {
                        adj[dep].push_back( id );
                        indeg[id] += 1;
                    }
                }
            }
            auto cmp = []( const mod_id &a, const mod_id &b ) {
                const bool a_valid = a.is_valid();
                const bool b_valid = b.is_valid();
                if( a_valid != b_valid ) {
                    return !a_valid; // valid first
                }
                if( a_valid && b_valid ) {
                    if( a->core != b->core ) {
                        return !a->core; // core first
                    }
                    if( a->category.first != b->category.first ) {
                        return a->category.first > b->category.first;
                    }
                    const std::string na = a->name();
                    const std::string nb = b->name();
                    if( na != nb ) {
                        return na > nb;
                    }
                }
                return a.str() > b.str();
            };
            std::priority_queue<mod_id, std::vector<mod_id>, decltype( cmp )> ready( cmp );
            for( const mod_id &id : items ) {
                if( indeg[id] == 0 ) {
                    ready.push( id );
                }
            }
            std::vector<mod_id> sorted;
            sorted.reserve( items.size() );
            std::set<mod_id> placed;
            while( !ready.empty() ) {
                const mod_id cur = ready.top();
                ready.pop();
                sorted.push_back( cur );
                placed.insert( cur );
                for( const mod_id &nxt : adj[cur] ) {
                    if( --indeg[nxt] == 0 ) {
                        ready.push( nxt );
                    }
                }
            }
            for( const mod_id &id : items ) {
                if( placed.count( id ) == 0 ) {
                    sorted.push_back( id );
                }
            }
            const bool changed = ( sorted != draft_active );
            draft_active = std::move( sorted );
            refilter();
            set_toast( changed
                       ? fp3d_ui::text( "Active mods sorted by core and dependency order.",
                                        "已按核心与依赖顺序自动排序。" )
                       : fp3d_ui::text( "Load order is already sorted.",
                                        "当前加载顺序已是最优。" ),
                       col_accent );
        }

        void apply_preset_list( const std::vector<mod_id> &preset, const std::string &label ) {
            std::vector<mod_id> next;
            for( const mod_id &id : preset ) {
                try_add_silent( id, next );
            }
            draft_active = std::move( next );
            refilter();
            if( !draft_active.empty() && !contains_mod( draft_active, selected_id ) ) {
                selected_id = draft_active.front();
                selected_in_active = true;
            }
            set_toast( label, col_accent );
        }

        const banner_entry &get_banner( const mod_id &id ) {
            auto &entry = banners[id];
            if( entry.attempted ) {
                return entry;
            }
            entry.attempted = true;
            if( !id.is_valid() || !imclient || !imclient->sdl_renderer ) {
                return entry;
            }
            const MOD_INFORMATION &mod = *id;
            for( const std::string &img_name : mod.loading_images ) {
                for( const cata_path &img_path : get_files_from_path( img_name, mod.path, true ) ) {
                    const std::string utf8_path = img_path.generic_u8string();
                    SDL_Surface_Ptr raw( IMG_Load( utf8_path.c_str() ) );
                    if( !raw ) {
                        continue;
                    }
                    SDL_Surface_Ptr converted( SDL_ConvertSurface( raw.get(), SDL_PIXELFORMAT_RGBA32 ) );
                    SDL_Surface *src = converted ? converted.get() : raw.get();
                    entry.tex.reset( SDL_CreateTextureFromSurface( imclient->sdl_renderer.get(), src ) );
                    if( entry.tex ) {
                        entry.w = src->w;
                        entry.h = src->h;
                        return entry;
                    }
                }
            }
            return entry;
        }

        void draw_banner( const mod_id &id, const ImVec2 &size ) {
            const ImVec2 pos = ImGui::GetCursorScreenPos();
            const ImVec2 end( pos.x + size.x, pos.y + size.y );
            ImDrawList *draw = ImGui::GetWindowDrawList();

            const banner_entry &banner = get_banner( id );
            if( banner.tex && banner.w > 0 && banner.h > 0 ) {
                // Cover-crop cleanly so the banner always fills the card without stretching.
                const float dst_aspect = size.x / std::max( 1.f, size.y );
                const float src_aspect = static_cast<float>( banner.w ) / static_cast<float>( banner.h );
                ImVec2 uv0( 0.f, 0.f ), uv1( 1.f, 1.f );
                if( src_aspect > dst_aspect ) {
                    const float span = dst_aspect / src_aspect;
                    uv0.x = ( 1.f - span ) * 0.5f;
                    uv1.x = 1.f - uv0.x;
                } else {
                    const float span = src_aspect / dst_aspect;
                    uv0.y = ( 1.f - span ) * 0.5f;
                    uv1.y = 1.f - uv0.y;
                }
                ImGui::Image( reinterpret_cast<ImTextureID>( banner.tex.get() ), size, uv0, uv1 );
                // Subtle dark bottom vignette and crisp gold-gray border.
                draw->AddRectFilledMultiColor(
                    { pos.x, end.y - size.y * 0.30f }, end,
                    col32( 16, 17, 19, 0 ), col32( 16, 17, 19, 0 ),
                    col32( 16, 17, 19, 150 ), col32( 16, 17, 19, 150 ) );
                draw->AddRect( pos, end, rgb_to_u32( col_border ), 2.f, 0, 1.0f );
                return;
            }

            // Stylized gray-gold fallback card when a mod has no loading_image preview.
            ImGui::Dummy( size );
            draw->AddRectFilledMultiColor(
                pos, end,
                col32( 36, 35, 31, 255 ), col32( 26, 28, 31, 255 ),
                col32( 18, 20, 22, 255 ), col32( 29, 28, 25, 255 ) );

            // Subtle architectural diagonal lines in background
            draw->PushClipRect( pos, end, true );
            for( float dx = -size.y; dx < size.x + size.y; dx += 24.f ) {
                draw->AddLine( { pos.x + dx, end.y }, { pos.x + dx + size.y * 0.6f, pos.y },
                               col32( 224, 177, 95, 10 ), 1.0f );
            }
            const bool is_core = id.is_valid() && id->core;
            if( is_core ) {
                draw->AddRectFilledMultiColor(
                    pos, { end.x, pos.y + 3.f },
                    rgb_to_u32( col_accent, 230 ), rgb_to_u32( col_gold_dim, 120 ),
                    rgb_to_u32( col_gold_dim, 0 ), rgb_to_u32( col_accent, 0 ) );
            }
            // Corner gold ticks
            const float tick = 12.f;
            const ImU32 tick_col = rgb_to_u32( is_core ? col_accent : col_gold_dim, 175 );
            draw->AddLine( { pos.x + 8.f, pos.y + 8.f }, { pos.x + 8.f + tick, pos.y + 8.f }, tick_col, 1.5f );
            draw->AddLine( { pos.x + 8.f, pos.y + 8.f }, { pos.x + 8.f, pos.y + 8.f + tick }, tick_col, 1.5f );
            draw->AddLine( { end.x - 8.f, end.y - 8.f }, { end.x - 8.f - tick, end.y - 8.f }, tick_col, 1.5f );
            draw->AddLine( { end.x - 8.f, end.y - 8.f }, { end.x - 8.f, end.y - 8.f - tick }, tick_col, 1.5f );

            const MOD_INFORMATION *mod = id.is_valid() ? &id.obj() : nullptr;
            const float icon_r = std::min( 22.f, size.y * 0.14f );
            const ImVec2 icon_c( pos.x + size.x * 0.5f, pos.y + size.y * 0.36f );
            draw->AddCircleFilled( icon_c, icon_r * 1.65f, col32( 224, 177, 95, is_core ? 28 : 14 ), 24 );
            draw->AddCircle( icon_c, icon_r * 1.65f, rgb_to_u32( is_core ? col_accent : col_border, 140 ), 24, 1.0f );
            draw_icon_mod_badge( draw, icon_c, icon_r, mod );

            // Mod name + category tag centered inside banner card
            const std::string title = mod_display_name( id );
            const float title_y = icon_c.y + icon_r * 2.0f;
            const float avail_w = size.x - 36.f;
            ImFont *font = ImGui::GetFont();
            const float big_size = ImGui::GetFontSize() * 1.28f;
            const std::string short_title = truncate_to_width( title, avail_w * ( ImGui::GetFontSize() / big_size ) );
            const ImVec2 tsz = font->CalcTextSizeA( big_size, avail_w, 0.f, short_title.c_str() );
            draw->AddText( font, big_size,
                           { pos.x + ( size.x - tsz.x ) * 0.5f, title_y },
                           rgb_to_u32( col_text_main ), short_title.c_str() );

            const std::string tag = mod ? mod_category_label( *mod ) : fp3d_ui::text( "Missing Mod", "缺失模组" );
            const ImVec2 tag_sz = ImGui::CalcTextSize( tag.c_str() );
            const float pill_y = title_y + tsz.y + 8.f;
            if( pill_y + tag_sz.y + 8.f < end.y - 6.f ) {
                const ImVec2 pmin( pos.x + ( size.x - tag_sz.x ) * 0.5f - 8.f, pill_y );
                const ImVec2 pmax( pos.x + ( size.x + tag_sz.x ) * 0.5f + 8.f, pill_y + tag_sz.y + 4.f );
                draw->AddRectFilled( pmin, pmax, col32( 48, 43, 33, 210 ), 2.f );
                draw->AddRect( pmin, pmax, rgb_to_u32( col_gold_dim, 160 ), 2.f, 0, 1.0f );
                draw->AddText( { pmin.x + 8.f, pmin.y + 2.f },
                               rgb_to_u32( col_accent ), tag.c_str() );
            }
            draw->PopClipRect();
            draw->AddRect( pos, end, rgb_to_u32( col_border ), 2.f, 0, 1.0f );
        }

        void draw_mod_row( const mod_id &id, int row_index, bool is_active_col,
                           size_t order_idx, bool show_order_num ) {
            const bool is_selected = ( selected_id == id && selected_in_active == is_active_col );
            const bool valid = id.is_valid();
            const MOD_INFORMATION *mod = valid ? &id.obj() : nullptr;
            const bool incompatible = !valid || !find_conflicts( id, draft_active ).empty();
            const bool err = !valid || has_node_errors( id );

            ImGui::PushID( is_active_col ? "act" : "inact" );
            ImGui::PushID( row_index );
            const float row_h = ImGui::GetTextLineHeight() + 7.f;
            const ImVec2 rmin = ImGui::GetCursorScreenPos();
            const float full_w = ImGui::GetContentRegionAvail().x;
            const ImVec2 rmax( rmin.x + full_w, rmin.y + row_h );

            ImDrawList *draw = ImGui::GetWindowDrawList();
            if( is_selected ) {
                draw->AddRectFilled( rmin, rmax, rgb_to_u32( col_sel_gold_bg, 255 ), 1.f );
            }

            const bool clicked = ImGui::Selectable( "##row", is_selected,
                                                    ImGuiSelectableFlags_AllowDoubleClick,
                                                    ImVec2( 0.f, row_h ) );
            const bool hovered = ImGui::IsItemHovered();
            if( hovered && !is_selected ) {
                draw->AddRectFilled( rmin, rmax, rgb_to_u32( col_hover, 185 ), 1.f );
            }
            if( is_selected ) {
                draw->AddRectFilled( { rmin.x, rmin.y + 1.f }, { rmin.x + 2.5f, rmax.y - 1.f },
                                     rgb_to_u32( col_accent ) );
            }

            if( clicked ) {
                selected_id = id;
                selected_in_active = is_active_col;
                if( !read_only && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
                    if( is_active_col ) {
                        disable_mod( id );
                    } else {
                        enable_mod( id );
                    }
                    ImGui::PopID();
                    ImGui::PopID();
                    return;
                }
            }

            // Drag-and-drop source & reorder target
            if( !read_only ) {
                if( ImGui::BeginDragDropSource( ImGuiDragDropFlags_SourceAllowNullID ) ) {
                    drag_active = true;
                    drag_from_active = is_active_col;
                    drag_mod_id = id;
                    ImGui::SetDragDropPayload( "CDDA_MOD_ID", id.c_str(), id.str().size() + 1 );
                    ImGui::TextColored( rgb_to_vec4( col_accent ), "%s", mod_display_name( id ).c_str() );
                    ImGui::EndDragDropSource();
                }
                if( is_active_col && ImGui::BeginDragDropTarget() ) {
                    const float mid_y = ( rmin.y + rmax.y ) * 0.5f;
                    const bool after = ImGui::GetIO().MousePos.y >= mid_y;
                    const float line_y = after ? rmax.y : rmin.y;
                    draw->AddLine( { rmin.x + 2.f, line_y }, { rmax.x - 2.f, line_y },
                                   rgb_to_u32( col_accent ), 2.0f );
                    if( const ImGuiPayload *payload = ImGui::AcceptDragDropPayload( "CDDA_MOD_ID" ) ) {
                        const mod_id dropped( static_cast<const char *>( payload->Data ) );
                        if( drag_from_active ) {
                            reorder_active_to( dropped, id, after );
                        } else {
                            enable_mod( dropped );
                            if( contains_mod( draft_active, dropped ) ) {
                                reorder_active_to( dropped, id, after );
                            }
                        }
                        drag_active = false;
                        ImGui::EndDragDropTarget();
                        ImGui::PopID();
                        ImGui::PopID();
                        return;
                    }
                    ImGui::EndDragDropTarget();
                }
            }

            if( ImGui::IsItemVisible() ) {
                float x = rmin.x + 8.f;
                const float cy = ( rmin.y + rmax.y ) * 0.5f;
                draw_icon_mod_badge( draw, { x + 6.f, cy }, 6.5f, mod );
                x += 18.f;

                if( incompatible || err ) {
                    draw_icon_warning( draw, { x + 6.f, cy }, 6.2f,
                                       rgb_to_u32( incompatible ? col_warn_amber : col_warn_red ),
                                       col32( 24, 22, 18, 255 ) );
                    x += 17.f;
                }

                float right_reserve = 8.f;
                std::string num_str;
                if( show_order_num ) {
                    num_str = string_format( "%zu", order_idx + 1 );
                    right_reserve += ImGui::CalcTextSize( num_str.c_str() ).x + 6.f;
                }

                const float text_max_w = std::max( 20.f, rmax.x - x - right_reserve );
                const std::string name_text = truncate_to_width( mod_display_name( id ), text_max_w );
                ImU32 text_col = rgb_to_u32( col_text_main );
                if( !valid ) {
                    text_col = rgb_to_u32( col_warn_red );
                } else if( incompatible ) {
                    text_col = rgb_to_u32( col_warn_amber );
                } else if( is_selected ) {
                    text_col = col32( 252, 244, 220, 255 );
                } else if( mod && mod->obsolete ) {
                    text_col = rgb_to_u32( col_text_dim );
                }
                const float ty = rmin.y + ( row_h - ImGui::GetTextLineHeight() ) * 0.5f;
                draw->AddText( { x, ty }, text_col, name_text.c_str() );

                if( show_order_num ) {
                    const float nx = rmax.x - right_reserve + 2.f;
                    draw->AddText( { nx, ty }, rgb_to_u32( col_text_dim ), num_str.c_str() );
                }
            }

            if( hovered && !ImGui::IsMouseDragging( ImGuiMouseButton_Left ) ) {
                ImGui::BeginTooltip();
                ImGui::TextColored( rgb_to_vec4( col_accent ), "%s", mod_display_name( id ).c_str() );
                ImGui::TextDisabled( "ID: %s", id.c_str() );
                if( !valid ) {
                    ImGui::TextColored( rgb_to_vec4( col_warn_red ), "%s",
                                        fp3d_ui::text( "Not installed locally", "本地未安装" ) );
                } else if( incompatible ) {
                    ImGui::TextColored( rgb_to_vec4( col_warn_amber ), "%s",
                                        fp3d_ui::text( "Conflicts with active mod", "与当前已启用模组冲突" ) );
                } else if( err ) {
                    ImGui::TextColored( rgb_to_vec4( col_warn_red ), "%s",
                                        fp3d_ui::text( "Dependency error", "依赖异常" ) );
                }
                ImGui::EndTooltip();
            }

            if( scroll_to_selected && is_selected ) {
                ImGui::SetScrollHereY();
                scroll_to_selected = false;
            }

            ImGui::PopID();
            ImGui::PopID();
        }

        void draw_list_column( const char *child_id, const std::vector<mod_id> &list,
                               bool is_active_col, const ImVec2 &size, const char *empty_msg ) {
            ImGui::PushStyleColor( ImGuiCol_ChildBg, rgb_to_vec4( col_list_bg ) );
            ImGui::PushStyleColor( ImGuiCol_Border, rgb_to_vec4( col_border ) );
            ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 3.f, 4.f ) );
            ImGui::BeginChild( child_id, size, ImGuiChildFlags_Borders );

            if( list.empty() ) {
                ImGui::Dummy( ImVec2( 0.f, 12.f ) );
                const float tw = ImGui::CalcTextSize( empty_msg ).x;
                ImGui::SetCursorPosX( std::max( 8.f, ( ImGui::GetContentRegionAvail().x - tw ) * 0.5f ) );
                ImGui::TextDisabled( "%s", empty_msg );
            } else {
                const size_t revision = list_revision;
                ImGuiListClipper clipper;
                clipper.Begin( static_cast<int>( list.size() ) );
                const auto include = [&]( const mod_id &id ) {
                    const auto it = std::find( list.begin(), list.end(), id );
                    if( it != list.end() ) {
                        clipper.IncludeItemByIndex( static_cast<int>( it - list.begin() ) );
                    }
                };
                if( scroll_to_selected && selected_in_active == is_active_col ) {
                    include( selected_id );
                }
                if( drag_from_active == is_active_col && ImGui::GetDragDropPayload() ) {
                    include( drag_mod_id );
                }
                while( revision == list_revision && clipper.Step() ) {
                    for( int i = clipper.DisplayStart; i < clipper.DisplayEnd && revision == list_revision; ++i ) {
                        // Double-click and drop can rebuild both vectors during draw_mod_row.
                        const mod_id id = list[i];
                        size_t order_idx = i;
                        if( read_only && is_active_col && !search_query.empty() ) {
                            const auto it = std::find( draft_active.begin(), draft_active.end(), id );
                            if( it != draft_active.end() ) {
                                order_idx = static_cast<size_t>( it - draft_active.begin() );
                            }
                        }
                        draw_mod_row( id, i, is_active_col, order_idx, read_only && is_active_col );
                    }
                }
            }

            // Drop target on empty area of the column container
            if( !read_only ) {
                const float remain_y = std::max( 24.f, ImGui::GetContentRegionAvail().y );
                ImGui::Dummy( ImVec2( ImGui::GetContentRegionAvail().x, remain_y ) );
                if( ImGui::BeginDragDropTarget() ) {
                    if( const ImGuiPayload *payload = ImGui::AcceptDragDropPayload( "CDDA_MOD_ID" ) ) {
                        const mod_id dropped( static_cast<const char *>( payload->Data ) );
                        if( is_active_col && !drag_from_active ) {
                            enable_mod( dropped );
                        } else if( !is_active_col && drag_from_active ) {
                            disable_mod( dropped );
                        }
                        drag_active = false;
                    }
                    ImGui::EndDragDropTarget();
                }
            }

            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor( 2 );
        }

        void draw_detail_pane( float width, float height ) {
            ImGui::BeginChild( "##mod-detail", ImVec2( width, height ), ImGuiChildFlags_None );
            if( selected_id.is_empty() ) {
                ImGui::Dummy( ImVec2( 0.f, height * 0.35f ) );
                const char *msg = fp3d_ui::text( "Select a mod to inspect details.", "点击左侧模组查看详情。" );
                ImGui::SetCursorPosX( std::max( 8.f, ( width - ImGui::CalcTextSize( msg ).x ) * 0.5f ) );
                ImGui::TextDisabled( "%s", msg );
                ImGui::EndChild();
                return;
            }

            const bool valid = selected_id.is_valid();
            const MOD_INFORMATION *mod = valid ? &selected_id.obj() : nullptr;
            const bool is_active = contains_mod( draft_active, selected_id );
            const auto conflicts = find_conflicts( selected_id, draft_active );
            const std::string err_note = node_error_text( selected_id );

            // Preview banner (matches Image 2 proportions)
            const float banner_h = std::clamp( height * 0.35f, 130.f, 235.f );
            draw_banner( selected_id, ImVec2( width, banner_h ) );
            ImGui::Spacing();

            // Title row
            {
                ImFont *font = ImGui::GetFont();
                const float big_size = ImGui::GetFontSize() * 1.42f;
                const std::string title = mod_display_name( selected_id );
                const ImVec2 tpos = ImGui::GetCursorScreenPos();
                const float title_max_w = read_only ? width : ( width - 104.f );
                const ImVec2 tsz = font->CalcTextSizeA( big_size, title_max_w, 0.f, title.c_str() );
                ImGui::GetWindowDrawList()->AddText(
                    font, big_size, tpos,
                    rgb_to_u32( valid ? col_text_main : col_warn_red ),
                    title.c_str(), nullptr, title_max_w );
                ImGui::Dummy( ImVec2( title_max_w, std::max( ImGui::GetTextLineHeight() * 1.45f, tsz.y + 4.f ) ) );
            }

            // Metadata block + right-aligned Enable/Disable button (matches Image 2!)
            const float btn_w = 88.f;
            const float meta_w = read_only ? width : std::max( 120.f, width - btn_w - 14.f );
            ImGui::BeginGroup();
            ImGui::PushTextWrapPos( ImGui::GetCursorPosX() + meta_w );

            auto meta_line = [&]( const char *label, const std::string &value, world_panel_style::rgb val_col ) {
                ImGui::TextColored( rgb_to_vec4( col_text_muted ), "%s", label );
                ImGui::SameLine( 0.f, 4.f );
                ImGui::TextColored( rgb_to_vec4( val_col ), "%s", value.c_str() );
            };

            if( valid ) {
                if( !mod->authors.empty() ) {
                    meta_line( fp3d_ui::text( "Author:", "作者：" ), join_set( mod->authors ), col_text_main );
                }
                if( !mod->maintainers.empty() ) {
                    meta_line( fp3d_ui::text( "Maintainer:", "维护者：" ),
                               join_set( mod->maintainers ), col_text_main );
                }
                meta_line( "ID:", selected_id.str(), col_text_muted );
                std::string cat_ver = mod_category_label( *mod );
                if( !mod->version.empty() ) {
                    cat_ver += string_format( "   ·   %s %s",
                                              fp3d_ui::text( "Version:", "版本：" ), mod->version );
                }
                meta_line( fp3d_ui::text( "Category:", "分类：" ), cat_ver,
                           mod->core ? col_accent : col_text_main );

                if( !mod->dependencies.empty() ) {
                    ImGui::TextColored( rgb_to_vec4( col_text_muted ), "%s",
                                        fp3d_ui::text( "Dependencies:", "依赖：" ) );
                    for( size_t i = 0; i < mod->dependencies.size(); ++i ) {
                        const mod_id &dep = mod->dependencies[i];
                        ImGui::SameLine( 0.f, 6.f );
                        const bool dep_valid = dep.is_valid();
                        const bool dep_active = contains_mod( draft_active, dep );
                        const world_panel_style::rgb dc = !dep_valid ? col_warn_red :
                                                          dep_active ? col_ok_sage : col_warn_amber;
                        ImGui::TextColored( rgb_to_vec4( dc ), "[%s]", mod_display_name( dep ).c_str() );
                    }
                }
                if( !mod->conflicts.empty() ) {
                    ImGui::TextColored( rgb_to_vec4( col_text_muted ), "%s",
                                        fp3d_ui::text( "Conflicts:", "冲突：" ) );
                    for( const mod_id &cf : mod->conflicts ) {
                        ImGui::SameLine( 0.f, 6.f );
                        const bool cf_active = contains_mod( draft_active, cf );
                        ImGui::TextColored( rgb_to_vec4( cf_active ? col_warn_red : col_text_muted ),
                                            "[%s]", mod_display_name( cf ).c_str() );
                    }
                }
            } else {
                meta_line( "ID:", selected_id.str(), col_warn_red );
            }
            ImGui::PopTextWrapPos();
            ImGui::EndGroup();

            if( !read_only ) {
                const float group_top_y = ImGui::GetItemRectMin().y;
                const float saved_y = ImGui::GetCursorPosY();
                const ImVec2 btn_screen( ImGui::GetWindowPos().x + width - btn_w, group_top_y );
                ImGui::SetCursorScreenPos( btn_screen );
                const bool can_enable = valid && conflicts.empty() && !has_node_errors( selected_id );
                if( is_active ) {
                    if( draw_styled_button( fp3d_ui::text( "Disable", "禁用" ), ImVec2( btn_w, 30.f ), false, true ) ) {
                        disable_mod( selected_id );
                    }
                } else {
                    if( draw_styled_button( fp3d_ui::text( "Enable", "启用" ), ImVec2( btn_w, 30.f ), true, can_enable ) ) {
                        enable_mod( selected_id );
                    }
                }
                ImGui::SetCursorPosY( std::max( saved_y, ImGui::GetCursorPosY() + 6.f ) );
                ImGui::SetCursorPosX( 0.f );
            }

            // Warning banner (errors / conflicts / missing locally)
            if( !conflicts.empty() || !err_note.empty() ) {
                ImGui::Spacing();
                const bool fatal = !valid || !err_note.empty();
                const world_panel_style::rgb wcol = fatal ? col_warn_red : col_warn_amber;
                ImGui::PushStyleColor( ImGuiCol_ChildBg, col32( fatal ? 58 : 54, 34, 28, 220 ) );
                ImGui::PushStyleColor( ImGuiCol_Border, rgb_to_vec4( wcol, 0.85f ) );
                ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 10.f, 7.f ) );
                const float warn_h = std::min( 78.f, ImGui::GetTextLineHeightWithSpacing() * 2.4f + 14.f );
                ImGui::BeginChild( "##mod-warn", ImVec2( width, warn_h ), ImGuiChildFlags_Borders );
                if( !conflicts.empty() ) {
                    std::vector<std::string> names;
                    for( const mod_id &c : conflicts ) {
                        names.push_back( mod_display_name( c ) );
                    }
                    ImGui::PushStyleColor( ImGuiCol_Text, rgb_to_vec4( col_warn_amber ) );
                    ImGui::TextWrapped( fp3d_ui::text( "Conflicts with active mod(s): %s", "与已启用模组冲突：%s" ),
                                        join_strings( names ).c_str() );
                    ImGui::PopStyleColor();
                }
                if( !err_note.empty() ) {
                    ImGui::PushStyleColor( ImGuiCol_Text, rgb_to_vec4( col_warn_red ) );
                    ImGui::TextWrapped( "%s", err_note.c_str() );
                    ImGui::PopStyleColor();
                }
                ImGui::EndChild();
                ImGui::PopStyleVar();
                ImGui::PopStyleColor( 2 );
            }

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // Scrollable description area
            const float desc_h = std::max( 40.f, ImGui::GetContentRegionAvail().y );
            ImGui::PushStyleColor( ImGuiCol_ChildBg, rgb_to_vec4( col_panel_bg ) );
            ImGui::PushStyleVar( ImGuiStyleVar_ChildBorderSize, 0.f );
            ImGui::BeginChild( "##mod-desc", ImVec2( width, desc_h ), ImGuiChildFlags_None );
            if( valid ) {
                const std::string desc = remove_color_tags( mod->description.translated() );
                if( !desc.empty() ) {
                    ImGui::PushStyleColor( ImGuiCol_Text, rgb_to_vec4( { 222, 219, 210 } ) );
                    ImGui::TextWrapped( "%s", desc.c_str() );
                    ImGui::PopStyleColor();
                } else {
                    ImGui::TextDisabled( "%s", fp3d_ui::text( "No description provided.", "暂无模组简介。" ) );
                }
                if( is_active ) {
                    const auto deps = active_dependents_of( selected_id );
                    if( !deps.empty() ) {
                        std::vector<std::string> names;
                        for( const mod_id &d : deps ) {
                            names.push_back( mod_display_name( d ) );
                        }
                        ImGui::Spacing();
                        ImGui::Separator();
                        ImGui::Spacing();
                        ImGui::TextColored( rgb_to_vec4( col_gold_dim ),
                                            fp3d_ui::text( "Required by active mod(s): %s", "被以下已启用模组依赖：%s" ),
                                            join_strings( names ).c_str() );
                    }
                }
            } else {
                ImGui::TextColored( rgb_to_vec4( col_warn_red ), "%s",
                                    fp3d_ui::text( "This mod is listed by the world/host, but is not installed on this device.",
                                                   "此模组存在于世界/房间模组列表中，但当前设备未安装。" ) );
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();

            ImGui::EndChild();
        }

        void draw_controls() override {
            // Subtle top gold accent hairline across the modal
            {
                const ImVec2 wpos = ImGui::GetWindowPos();
                const ImVec2 wsz = ImGui::GetWindowSize();
                ImGui::GetWindowDrawList()->AddRectFilledMultiColor(
                    wpos, { wpos.x + wsz.x, wpos.y + 2.f },
                    rgb_to_u32( col_accent, 215 ), rgb_to_u32( col_gold_dim, 90 ),
                    rgb_to_u32( col_gold_dim, 0 ), rgb_to_u32( col_accent, 0 ) );
            }

            // Ctrl+F shortcut focuses search bar
            if( ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed( ImGuiKey_F, false ) ) {
                focus_search = true;
            }
            if( ImGui::IsKeyPressed( ImGuiKey_Escape, false ) ) {
                if( ImGui::GetIO().WantTextInput && !search_query.empty() ) {
                    search_query.clear();
                    refilter();
                } else {
                    result = result_state::canceled;
                    is_open = false;
                }
            }
            if( !read_only && !ImGui::GetIO().WantTextInput && ImGui::GetIO().KeyShift ) {
                if( ImGui::IsKeyPressed( ImGuiKey_UpArrow, true ) && selected_in_active ) {
                    shift_active_mod( selected_id, -1 );
                }
                if( ImGui::IsKeyPressed( ImGuiKey_DownArrow, true ) && selected_in_active ) {
                    shift_active_mod( selected_id, 1 );
                }
            }

            const ImVec2 avail = ImGui::GetContentRegionAvail();
            const float btn_h = ImGui::GetFrameHeight() + 6.f;
            const float footer_h = btn_h + 22.f;
            const float close_btn_sz = 26.f;
            const float body_h = std::max( 200.f, avail.y - footer_h );

            const float gap = 16.f;
            const float left_w = std::floor( ( avail.x - gap ) * ( read_only ? 0.40f : 0.50f ) );
            const float right_w = std::max( 200.f, avail.x - left_w - gap );

            // Top-right close X button (floating neatly at corner just like Image 2)
            {
                const ImVec2 wpos = ImGui::GetWindowPos();
                const ImVec2 wsz = ImGui::GetWindowSize();
                const ImVec2 cpos( wpos.x + wsz.x - close_btn_sz - 10.f, wpos.y + 8.f );
                const ImVec2 saved = ImGui::GetCursorScreenPos();
                ImGui::SetCursorScreenPos( cpos );
                ImGui::PushStyleColor( ImGuiCol_Button, ImVec4( 0.f, 0.f, 0.f, 0.f ) );
                ImGui::PushStyleColor( ImGuiCol_ButtonHovered, rgb_to_vec4( col_hover ) );
                ImGui::PushStyleColor( ImGuiCol_ButtonActive, rgb_to_vec4( col_sec_btn_act ) );
                ImGui::PushStyleColor( ImGuiCol_Border, ImVec4( 0.f, 0.f, 0.f, 0.f ) );
                if( ImGui::Button( "##mod-close-x", ImVec2( close_btn_sz, close_btn_sz ) ) ) {
                    result = result_state::canceled;
                    is_open = false;
                }
                const bool hov = ImGui::IsItemHovered();
                const ImVec2 ctr( cpos.x + close_btn_sz * 0.5f, cpos.y + close_btn_sz * 0.5f );
                draw_icon_close_x( ImGui::GetWindowDrawList(), ctr, 6.f,
                                   rgb_to_u32( hov ? col_accent : col_text_muted ) );
                ImGui::PopStyleColor( 4 );
                ImGui::SetCursorScreenPos( saved );
            }

            // ---- LEFT SECTION: Search + Auto Sort + Tab Strip + Two Columns ----
            ImGui::BeginChild( "##mod-left", ImVec2( left_w, body_h ), ImGuiChildFlags_None );
            {
                const char *sort_label = fp3d_ui::text( "Auto Sort", "自动排序" );
                const float sort_w = read_only ? 0.f : calc_button_width( sort_label, 108.f, 26.f );
                const float search_icon_w = 24.f;
                const float clear_w = search_query.empty() ? 0.f : 24.f;
                const float input_w = std::max( 80.f, left_w - search_icon_w - ( read_only ? 0.f : sort_w + 8.f ) - clear_w );

                const ImVec2 s_pos = ImGui::GetCursorScreenPos();
                const float s_h = ImGui::GetFrameHeight();
                draw_icon_search( ImGui::GetWindowDrawList(),
                                  { s_pos.x + 11.f, s_pos.y + s_h * 0.5f }, 6.5f,
                                  rgb_to_u32( col_accent, 215 ) );
                ImGui::SetCursorPosX( ImGui::GetCursorPosX() + search_icon_w );
                if( focus_search ) {
                    ImGui::SetKeyboardFocusHere();
                    focus_search = false;
                }
                ImGui::SetNextItemWidth( input_w );
                if( ImGui::InputTextWithHint( "##mod-search",
                                              fp3d_ui::text( "Search mod name / ID...", "搜索模组名称 / ID…" ),
                                              &search_query ) ) {
                    refilter();
                }
                if( !search_query.empty() ) {
                    ImGui::SameLine( 0.f, 0.f );
                    if( ImGui::Button( "x##clear-search", ImVec2( clear_w, s_h ) ) ) {
                        search_query.clear();
                        refilter();
                    }
                }
                if( !read_only ) {
                    ImGui::SameLine( 0.f, 8.f );
                    if( draw_styled_button( sort_label,
                                            ImVec2( sort_w, s_h ), true, draft_active.size() > 1 ) ) {
                        auto_sort_active();
                    }
                }
            }

            // Compact tab filter row (All / Default / Blacklist / Balance)
            if( !read_only ) {
                ImGui::Spacing();
                const auto &tabs = get_mod_list_tabs();
                const float tab_h = ImGui::GetTextLineHeight() + 8.f;
                for( size_t i = 0; i <= tabs.size(); ++i ) {
                    if( i > 0 ) {
                        ImGui::SameLine( 0.f, 4.f );
                    }
                    const std::string tlabel = ( i == 0 )
                                               ? fp3d_ui::text( "All", "全部" )
                                               : tabs[i - 1].second.translated();
                    const bool cur = ( active_tab == static_cast<int>( i ) );
                    const float tw = ImGui::CalcTextSize( tlabel.c_str() ).x + 18.f;
                    ImGui::PushStyleColor( ImGuiCol_Button,
                                           cur ? rgb_to_vec4( col_sel_gold_bg ) : ImVec4( 0.f, 0.f, 0.f, 0.f ) );
                    ImGui::PushStyleColor( ImGuiCol_ButtonHovered, rgb_to_vec4( col_hover ) );
                    ImGui::PushStyleColor( ImGuiCol_ButtonActive, rgb_to_vec4( col_sel_gold_bg ) );
                    ImGui::PushStyleColor( ImGuiCol_Border,
                                           cur ? rgb_to_vec4( col_gold_dim ) : rgb_to_vec4( col_border, 0.45f ) );
                    ImGui::PushStyleColor( ImGuiCol_Text,
                                           cur ? rgb_to_vec4( col_accent ) : rgb_to_vec4( col_text_muted ) );
                    if( ImGui::Button( tlabel.c_str(), ImVec2( tw, tab_h ) ) && !cur ) {
                        active_tab = static_cast<int>( i );
                        refilter();
                    }
                    if( cur ) {
                        const ImVec2 bmin = ImGui::GetItemRectMin();
                        const ImVec2 bmax = ImGui::GetItemRectMax();
                        ImGui::GetWindowDrawList()->AddRectFilled(
                            { bmin.x + 2.f, bmax.y - 2.f }, { bmax.x - 2.f, bmax.y },
                            rgb_to_u32( col_accent ) );
                    }
                    ImGui::PopStyleColor( 5 );
                }
            }

            ImGui::Spacing();
            const float col_header_h = ImGui::GetTextLineHeight() + 8.f;
            const float list_h = std::max( 80.f, ImGui::GetContentRegionAvail().y - col_header_h - 4.f );

            if( read_only ) {
                ImGui::TextColored( rgb_to_vec4( col_accent ), "%s",
                                    fp3d_ui::text( "Active Mods", "当前模组" ) );
                ImGui::SameLine( 0.f, 6.f );
                ImGui::TextDisabled( "(%zu)", filtered_active.size() );
                draw_list_column( "##list-active-ro", filtered_active, true, ImVec2( left_w, list_h ),
                                  fp3d_ui::text( "No active mods", "暂无已启用模组" ) );
            } else {
                const float col_gap = 10.f;
                const float col_w = std::floor( ( left_w - col_gap ) * 0.5f );
                const float col_w2 = left_w - col_w - col_gap;

                // Column headers
                const float header_y = ImGui::GetCursorPosY();
                ImGui::TextColored( rgb_to_vec4( col_text_main ), "%s",
                                    fp3d_ui::text( "Disabled", "禁用" ) );
                ImGui::SameLine( 0.f, 5.f );
                ImGui::TextDisabled( "(%zu)", filtered_inactive.size() );

                ImGui::SetCursorPos( ImVec2( col_w + col_gap, header_y ) );
                ImGui::TextColored( rgb_to_vec4( col_accent ), "%s",
                                    fp3d_ui::text( "Enabled", "启用" ) );
                ImGui::SameLine( 0.f, 5.f );
                ImGui::TextDisabled( "(%zu)", filtered_active.size() );

                // Compact vector Up/Down reorder buttons on the Enabled header right side
                const auto act_it = std::find( draft_active.begin(), draft_active.end(), selected_id );
                const bool has_act_sel = selected_in_active && act_it != draft_active.end();
                const size_t act_idx = has_act_sel
                                       ? static_cast<size_t>( std::distance( draft_active.begin(), act_it ) )
                                       : 0;
                const bool can_up = has_act_sel && mman_ui.can_shift_up( act_idx, draft_active );
                const bool can_dn = has_act_sel && mman_ui.can_shift_down( act_idx, draft_active );
                const float ud_w = 26.f;
                const float ud_h = ImGui::GetTextLineHeight() + 6.f;
                ImGui::SetCursorPos( ImVec2( left_w - ud_w * 2.f - 4.f, header_y - 3.f ) );
                if( draw_styled_button( "##mod-up", ImVec2( ud_w, ud_h ), false, can_up ) ) {
                    shift_active_mod( selected_id, -1 );
                }
                {
                    const ImVec2 bmin = ImGui::GetItemRectMin();
                    const ImVec2 bmax = ImGui::GetItemRectMax();
                    draw_icon_chevron( ImGui::GetWindowDrawList(),
                                       { ( bmin.x + bmax.x ) * 0.5f, ( bmin.y + bmax.y ) * 0.5f },
                                       4.5f, true,
                                       rgb_to_u32( can_up ? col_accent : col_text_dim ) );
                }
                ImGui::SameLine( 0.f, 4.f );
                if( draw_styled_button( "##mod-dn", ImVec2( ud_w, ud_h ), false, can_dn ) ) {
                    shift_active_mod( selected_id, 1 );
                }
                {
                    const ImVec2 bmin = ImGui::GetItemRectMin();
                    const ImVec2 bmax = ImGui::GetItemRectMax();
                    draw_icon_chevron( ImGui::GetWindowDrawList(),
                                       { ( bmin.x + bmax.x ) * 0.5f, ( bmin.y + bmax.y ) * 0.5f },
                                       4.5f, false,
                                       rgb_to_u32( can_dn ? col_accent : col_text_dim ) );
                }

                ImGui::SetCursorPosY( header_y + col_header_h );
                draw_list_column( "##list-inactive", filtered_inactive, false, ImVec2( col_w, list_h ),
                                  search_query.empty()
                                  ? fp3d_ui::text( "No disabled mods", "暂无未启用模组" )
                                  : fp3d_ui::text( "No matches", "无匹配结果" ) );
                ImGui::SameLine( 0.f, col_gap );
                draw_list_column( "##list-active", filtered_active, true, ImVec2( col_w2, list_h ),
                                  search_query.empty()
                                  ? fp3d_ui::text( "No enabled mods", "暂无已启用模组" )
                                  : fp3d_ui::text( "No matches", "无匹配结果" ) );
            }
            ImGui::EndChild();

            // Subtle vertical divider between Left lists and Right detail pane
            {
                const ImVec2 wpos = ImGui::GetWindowPos();
                const float dx = wpos.x + ImGui::GetStyle().WindowPadding.x + left_w + gap * 0.5f;
                const float y0 = wpos.y + ImGui::GetStyle().WindowPadding.y;
                const float y1 = y0 + body_h;
                ImGui::GetWindowDrawList()->AddLine( { dx, y0 }, { dx, y1 },
                                                     rgb_to_u32( col_border, 150 ), 1.0f );
            }

            // ---- RIGHT SECTION: Detail Pane ----
            ImGui::SameLine( 0.f, gap );
            const float right_top_pad = 26.f; // Clean clearance below top-right close X button
            ImGui::BeginGroup();
            ImGui::Dummy( ImVec2( 0.f, right_top_pad ) );
            draw_detail_pane( right_w, std::max( 120.f, body_h - right_top_pad ) );
            ImGui::EndGroup();

            // ---- BOTTOM ACTION BAR ----
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            const char *primary_label = read_only ? fp3d_ui::text( "Close", "关闭" )
                                                  : fp3d_ui::text( "Save & Apply", "保存并应用" );
            const float primary_w = calc_button_width( primary_label, read_only ? 120.f : 152.f, 36.f );
            const float primary_x = ImGui::GetStyle().WindowPadding.x + avail.x - primary_w;
            float left_end_x = ImGui::GetStyle().WindowPadding.x;

            if( !read_only ) {
                const char *lbl_default = fp3d_ui::text( "Save Default", "设为默认" );
                const char *lbl_revert  = fp3d_ui::text( "Revert", "重置改动" );
                const char *lbl_preset  = fp3d_ui::text( "Save / Load...", "保存/读取列表…" );
                const float w_default = calc_button_width( lbl_default, 108.f, 26.f );
                const float w_revert  = calc_button_width( lbl_revert, 104.f, 26.f );
                const float w_preset  = calc_button_width( lbl_preset, 152.f, 28.f );

                if( draw_styled_button( lbl_default, ImVec2( w_default, btn_h ), false, true ) ) {
                    if( mman_ui.active_manager.set_default_mods( draft_active ) ) {
                        set_toast( fp3d_ui::text( "Saved active list as default mods.",
                                                  "已将当前列表保存为默认模组。" ), col_ok_sage );
                    } else {
                        set_toast( fp3d_ui::text( "Failed to save default mods.",
                                                  "保存默认模组失败。" ), col_warn_red );
                    }
                }
                ImGui::SameLine( 0.f, 8.f );
                if( draw_styled_button( lbl_revert, ImVec2( w_revert, btn_h ), false,
                                        draft_active != initial_active ) ) {
                    apply_preset_list( initial_active,
                                       fp3d_ui::text( "Reverted to initial mod list.", "已恢复初始模组列表。" ) );
                }
                ImGui::SameLine( 0.f, 8.f );
                if( draw_styled_button( lbl_preset, ImVec2( w_preset, btn_h ), false, true ) ) {
                    ImGui::OpenPopup( "##mod-preset-popup" );
                }
                left_end_x = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x;
                if( ImGui::BeginPopup( "##mod-preset-popup" ) ) {
                    if( ImGui::MenuItem( fp3d_ui::text( "Save as default mod list", "保存为默认模组列表" ) ) ) {
                        if( mman_ui.active_manager.set_default_mods( draft_active ) ) {
                            set_toast( fp3d_ui::text( "Saved active list as default mods.",
                                                      "已将当前列表保存为默认模组。" ), col_ok_sage );
                        }
                    }
                    if( ImGui::MenuItem( fp3d_ui::text( "Load default mod list", "读取默认模组列表" ) ) ) {
                        apply_preset_list( mman_ui.active_manager.get_default_mods(),
                                           fp3d_ui::text( "Loaded default mod list.", "已读取默认模组列表。" ) );
                    }
                    if( ImGui::MenuItem( fp3d_ui::text( "Core mod only", "仅保留核心模组" ) ) ) {
                        std::vector<mod_id> core_only;
                        for( const mod_id &id : all_usable ) {
                            if( id.is_valid() && id->core ) {
                                core_only.push_back( id );
                                break;
                            }
                        }
                        apply_preset_list( core_only,
                                           fp3d_ui::text( "Reset to core mod only.", "已重置为仅核心模组。" ) );
                    }
                    if( world_generator && !world_generator->get_all_worlds().empty() ) {
                        ImGui::Separator();
                        if( ImGui::BeginMenu( fp3d_ui::text( "Copy from existing world", "从现有世界读取" ) ) ) {
                            for( const auto &[wname, wptr] : world_generator->get_all_worlds() ) {
                                if( !wptr ) {
                                    continue;
                                }
                                if( ImGui::MenuItem( wname.c_str() ) ) {
                                    apply_preset_list( wptr->active_mod_order,
                                                       string_format( fp3d_ui::text( "Loaded mods from world: %s",
                                                                      "已读取世界「%s」的模组配置。" ), wname ) );
                                }
                            }
                            ImGui::EndMenu();
                        }
                    }
                    ImGui::EndPopup();
                }
            }

            // Inline status toast (replaces blocking curses popups)
            bool left_has_item = !read_only;
            if( !toast.text.empty() && std::chrono::steady_clock::now() < toast.expires ) {
                const float max_toast_w = primary_x - left_end_x - 32.f;
                if( max_toast_w >= 80.f ) {
                    if( left_has_item ) {
                        ImGui::SameLine( 0.f, 16.f );
                    }
                    const std::string tmsg = truncate_to_width( toast.text, max_toast_w );
                    ImGui::TextColored( toast.color, "%s", tmsg.c_str() );
                    left_has_item = true;
                }
            }

            // Right-aligned primary action button
            if( left_has_item ) {
                ImGui::SameLine( primary_x );
            } else {
                ImGui::SetCursorPosX( primary_x );
            }
            if( read_only ) {
                if( draw_styled_button( primary_label, ImVec2( primary_w, btn_h ), true, true ) ) {
                    result = result_state::canceled;
                    is_open = false;
                }
            } else {
                if( draw_styled_button( primary_label, ImVec2( primary_w, btn_h ), true, true ) ) {
                    result = result_state::applied;
                    is_open = false;
                }
            }
            if( ++rendered_frames >= 2 ) {
                first_input_pending = false;
            }
        }
};

} // namespace

int mod_ui::show_manager_imgui( std::vector<mod_id> &active_mod_order, bool with_tabs )
{
    rim_mod_manager_window win( *this, active_mod_order, false, with_tabs );
    win.run();
    if( win.result == rim_mod_manager_window::result_state::applied ) {
        active_mod_order = std::move( win.draft_active );
        return with_tabs ? 1 : 0;
    }
    return with_tabs ? -999 : 0;
}

void mod_ui::show_active_mods_imgui( const std::vector<mod_id> &world_mods )
{
    rim_mod_manager_window win( *this, world_mods, true, false );
    win.run();
}
#endif
