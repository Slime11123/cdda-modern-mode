#include "fp3d_ui_language.h"
#include "fp3d_modern_ui.h"
#include "fp3d_survival_style.h"
#include "fp3d_survival_transparency.h"
#include "scoped_rng.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <variant>
#include "avatar.h"
#include "bionics.h"
#include "cata_imgui.h"
#include "cata_tiles.h"
#include "cata_scope_helpers.h"
#include "character_martial_arts.h"
#include "fp3d_compositor.h"
#include "fp3d_crafting.h"
#include "fp3d_bestiary.h"
#include "fp3d_abilities.h"
#include "fp3d_construction.h"
#include "fp3d_journal.h"
#include "fp3d_input.h"
#include "fp3d_materials.h"
#include "game.h"
#include "kill_tracker.h"
#include "fp3d_map.h"
#include "fp3d_body_figure.h"
#include "fp3d_hud.h"
#include "catacharset.h"
#include "cata_utility.h"
#include "cursesport.h"
#include "sdltiles.h"
#include "options.h"
#include "sdl_utils.h"
#include "fp3d_snapshot.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "imgui/imgui_stdlib.h"
#include "input_context.h"
#include "item.h"
#include "item_tname.h"
#include "profession.h"
#include "itype.h"
#include "output.h"
#include "overmap_ui.h"
#include "panels.h"
#include "widget.h"
#include "bodypart.h"
#include "display.h"
#include "effect.h"
#include "skill.h"
#include "map.h"
#include "martialarts.h"
#include "messages.h"
#include "mutation.h"
#include "ui_manager.h"
#include "units.h"
namespace fp3d_modern_ui
{
namespace
{
namespace palette = fp3d_survival_style;
bool resume_after_activity = false;

// Fade UI surfaces independently from foreground labels, icons and outlines.
class scoped_surface_opacity
{
    public:
        scoped_surface_opacity( float surface, float popup ) {
            for( ImGuiCol slot : slots ) {
                ImVec4 tint = ImGui::GetStyleColorVec4( slot );
                tint.w *= slot == ImGuiCol_PopupBg ? popup : surface;
                ImGui::PushStyleColor( slot, tint );
            }
        }

        ~scoped_surface_opacity() {
            ImGui::PopStyleColor( sizeof( slots ) / sizeof( slots[0] ) );
        }

        scoped_surface_opacity( const scoped_surface_opacity & ) = delete;
        scoped_surface_opacity &operator=( const scoped_surface_opacity & ) = delete;

    private:
        static constexpr ImGuiCol slots[] = {
            ImGuiCol_PopupBg, ImGuiCol_Button, ImGuiCol_ButtonHovered, ImGuiCol_ButtonActive,
            ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive,
            ImGuiCol_Header, ImGuiCol_HeaderHovered, ImGuiCol_HeaderActive,
            ImGuiCol_TitleBg, ImGuiCol_TitleBgActive, ImGuiCol_TitleBgCollapsed,
            ImGuiCol_ScrollbarBg, ImGuiCol_ScrollbarGrab, ImGuiCol_ScrollbarGrabHovered,
            ImGuiCol_ScrollbarGrabActive, ImGuiCol_TextSelectedBg, ImGuiCol_Tab,
            ImGuiCol_TabHovered, ImGuiCol_TabSelected, ImGuiCol_TabDimmed,
            ImGuiCol_TabDimmedSelected, ImGuiCol_TableHeaderBg, ImGuiCol_TableRowBg,
            ImGuiCol_TableRowBgAlt
        };
};

ImU32 health_tint( float remaining )
{
    return remaining <= .25f ? palette::danger : remaining <= .60f ? palette::warning : palette::normal;
}

void ratio_bar( float ratio, ImU32 tint )
{
    ImGui::PushStyleColor( ImGuiCol_PlotHistogram, palette::color( tint ) );
    ImGui::ProgressBar( std::clamp( ratio, 0.f, 1.f ), ImVec2( -1, 6 ), "" );
    ImGui::PopStyleColor();
}

bool detail_row( const char *label, bool chosen, float height = 0.f )
{
    ImGui::PushStyleColor( ImGuiCol_Header, ImGui::GetStyleColorVec4( ImGuiCol_HeaderActive ) );
    const bool pressed = ImGui::Selectable( label, chosen, 0, ImVec2( 0, height ) );
    ImGui::PopStyleColor();
    if( ImGui::CalcTextSize( label ).x > ImGui::GetItemRectSize().x ) {
        ImGui::SetItemTooltip( "%s", label );
    }
    return pressed;
}

std::string equipment_name( const item &object )
{
    auto segments = tname::default_tname;
    segments.reset( tname::segments::DURABILITY );
    return remove_color_tags( object.tname( 1, segments ) );
}

int remembered_page = 0;
int scale_choice = 0;
constexpr int mutations_page = 9;
constexpr int bionics_page = 10;
constexpr int styles_page = 11;
constexpr int bestiary_page_index = 12;

bool yellow_button( const char *label, const ImVec2 &size = ImVec2( 0, 0 ) )
{
    ImGui::PushStyleColor( ImGuiCol_Text, palette::color( palette::accent ) );
    const bool pressed = ImGui::Button( label, size );
    ImGui::PopStyleColor();
    return pressed;
}

bool yellow_small_button( const char *label )
{
    ImGui::PushStyleColor( ImGuiCol_Text, palette::color( palette::accent ) );
    const bool pressed = ImGui::SmallButton( label );
    ImGui::PopStyleColor();
    return pressed;
}

using fp3d_abilities::ability_request;
using fp3d_abilities::bionic_control;
using fp3d_abilities::bionic_request;

class panel : public cataimgui::window
{
        avatar &you;
        map &here;
        fp3d_inventory::model view;
        std::optional<tripoint_abs_ms> pickup_target;
        bool pickup_mode;
        bool thinking_pose = false;
        bool showing_panel = false;
        std::optional<tripoint_abs_ms> crafting_position;
        std::map<std::string, SDL_Texture_Ptr> icons;
        unsigned icon_revision = fp3d_materials::revision();
        SDL_Texture_Ptr background;
        std::set<size_t> selected;
        struct pickup_source {
            std::string name;
            std::string sprite;
            std::optional<size_t> group;
            std::optional<tripoint_abs_ms> tile;
        };
        std::vector<pickup_source> pickup_sources;
        size_t pickup_source_index = 0;
        bool pickup_source_changed = false;
        std::map<std::string, SDL_Texture_Ptr> pickup_icons;
        std::optional<ImVec2> marquee_origin;
        ImGuiID marquee_window = 0;
        std::optional<ImRect> marquee;
        std::optional<size_t> double_click_row;
        bool drawing_inventory_rows = false;
        std::set<size_t> marquee_selection;
        std::set<size_t> marquee_base;
        std::string mine_search;
        std::string near_search;
        std::string skill_search;
        bool bestiary_loaded = false;
        std::vector<fp3d_bestiary::record> bestiary;
        int bestiary_category = 0;
        std::string bestiary_search;
        std::string bestiary_selected_id;
        SDL_Texture_Ptr bestiary_icon;
        std::string bestiary_icon_id;
        std::vector<std::pair<std::string, std::string>> needs;
        std::vector<std::pair<std::string, std::string>> effects;
        struct skill_row {
            std::string name;
            std::string description;
            int practical;
            int theory;
            int exercise;
        };
        std::vector<skill_row> skills;
        bool recipes_loaded = false;
        std::vector<fp3d_crafting::entry> recipes;
        std::string recipe_search;
        std::string recipe_skill;
        std::string recipe_details;
        size_t selected_recipe = 0;
        int crafting_batch = 1;
        bool favorite_recipes_only = false;
        std::optional<crafting_category_id> recipe_category;
        std::optional<std::pair<recipe_id, bool>> pending_recipe_favorite;
        bool journal_loaded = false;
        fp3d_journal::model journal;
        int mission_state = 0;
        int selected_mission = -1;
        int selected_person = -1;
        std::string people_search;
        std::string mission_search;
        bool projects_loaded = false;
        std::vector<fp3d_construction::project> projects;
        std::string project_search;
        std::string project_category;
        std::string project_details;
        size_t selected_project = 0;
        int mine_category = 0;
        int near_category = 0;
        int sort_order = 0;
        int small_tab = 1;
        int side_page = 0;
        std::string gear_part;
        int character_page = 0;
        int inspected_stat = 0;
        bodypart_id inspected_part;
        trait_id inspected_trait;
        item_location inspected_gear;
        SDL_Texture_Ptr character_portrait;
        unsigned portrait_revision = 0;
        bool portrait_checked = false;
        bool map_loaded = false;
        fp3d_map::model map_view;
        SDL_Texture_Ptr overmap_image;
        SDL_Texture_Ptr sidebar_minimap;
        bool sidebar_minimap_ready = false;
        unsigned overmap_icons_revision = 0;
        tripoint_abs_omt map_center;
        std::optional<tripoint_abs_omt> map_selection;
        int map_radius = 32;
        bool show_map_route = true;
        std::optional<tripoint_abs_omt> pending_travel;
        std::optional<tripoint_abs_omt> note_edit_position;
        std::string note_draft;
        int note_color_choice = 0;
        std::optional<tripoint_abs_omt> map_context_position;
        tripoint_abs_omt map_drag_anchor;
        ImVec2 map_drag_start = ImVec2( 0, 0 );
        std::string note_status;
        bool confirm_note_delete = false;
        std::optional<std::pair<tripoint_abs_omt, std::string>> pending_note;
        int more_section = 0;
        std::optional<ability_request> pending_ability;
        bool ability_in_progress = false;
        bool messages_loaded = false;
        std::vector<std::pair<std::string, std::string>> messages;
        std::vector<std::string> message_previews;
        std::string message_search;
        std::string action_message;
        bool direct_action_completed = false;
        bool activity_pending = false;
        bool native_prompt_open = false;
        size_t selected_message = 0;
        int popup_quantity = 1;
        bool details_open = false;
        bool open_use = false;
        item_location use_item;
        std::vector<fp3d_inventory::use_option> item_uses;
        bool open_details = false;
        std::string details_text;
        float scale = 1;
        float surface_opacity = 1.f;

        ImU32 surface_color( ImU32 tint ) const {
            return ImGui::GetColorU32( tint, surface_opacity );
        }
        std::optional<fp3d_inventory::operation> result;
        void submit( fp3d_inventory::operation_kind kind, size_t index, item_location destination = {},
                     int quantity = 0, std::optional<tripoint_abs_ms> tile = std::nullopt, bool vehicle = false,
                     int pocket_index = -1 ) {
            if( activity_pending ) {
                action_message = fp3d_ui::text( "Transferring items. Please wait.", "正在转移物品，请稍候。" );
                return;
            }
            fp3d_inventory::operation action;
            action.kind = kind;
            action.destination = destination;
            action.destination_tile = tile;
            action.to_vehicle = vehicle;
            action.destination_pocket = pocket_index;
            if( selected.count( index ) && ( kind == fp3d_inventory::operation_kind::pickup ||
                                             kind == fp3d_inventory::operation_kind::drop || kind == fp3d_inventory::operation_kind::insert ||
                                             kind == fp3d_inventory::operation_kind::place ) ) {
                for( size_t id : selected ) {
                    if( ( kind == fp3d_inventory::operation_kind::pickup && !view.entries[id].nearby ) ||
                        ( kind == fp3d_inventory::operation_kind::drop && view.entries[id].nearby ) ) {
                        continue;
                    }
                    auto loc = view.entries[id].location;
                    if( loc ) {
                        action.items.emplace_back( loc, loc->count() );
                    }
                }
            } else {
                auto loc = view.entries[index].location;
                if( loc ) {
                    action.items.emplace_back( loc,
                                               quantity > 0 ? quantity : ImGui::GetIO().KeyShift ? loc->count() : 1 );
                }
            }
            if( kind != fp3d_inventory::operation_kind::insert && action.items.size() > 1 ) {
                const drop_locations dragged = action.items;
                action.items.remove_if( [&]( const drop_location &part ) {
                    auto ancestor = part.first;
                    while( ancestor.has_parent() ) {
                        ancestor = ancestor.parent_item();
                        if( std::any_of( dragged.begin(), dragged.end(), [&]( const drop_location &other ) {
                            return ancestor == other.first;
                        } ) ) {
                            return true;
                        }
                    }
                    return false;
                } );
            }
            action.best_effort = action.items.size() > 1;
            if( kind == fp3d_inventory::operation_kind::insert && !action.best_effort ) {
                std::string error;
                if( !fp3d_inventory::can_insert( action, you, here, error ) ) {
                    action_message = std::move( error );
                    return;
                }
            }
            const bool held_items = !action.items.empty() &&
                                    std::all_of( action.items.begin(), action.items.end(), [&]( const auto &part ) {
                return part.first.held_by( you );
            } );
            if( kind == fp3d_inventory::operation_kind::drop && !held_items ) {
                action_message = fp3d_ui::text( "Use Move to nearby source for items you aren't carrying.", "附近物品不能直接放下，请使用移动到附近来源。" );
                return;
            }
            const bool immediate = ( kind == fp3d_inventory::operation_kind::drop && held_items ) ||
                                   kind == fp3d_inventory::operation_kind::insert ||
                                   kind == fp3d_inventory::operation_kind::place ||
                                   kind == fp3d_inventory::operation_kind::pickup ||
                                   kind == fp3d_inventory::operation_kind::wield ||
                                   kind == fp3d_inventory::operation_kind::wear ||
                                   kind == fp3d_inventory::operation_kind::takeoff;
            result = std::move( action );
            if( !immediate ) {
                is_open = false;
            }
        }
        void target( fp3d_inventory::operation_kind kind, item_location destination = {},
                     std::optional<tripoint_abs_ms> tile = std::nullopt, bool vehicle = false,
                     int pocket_index = -1 ) {
            if( ImGui::BeginDragDropTarget() ) {
                if( const auto *payload = ImGui::AcceptDragDropPayload( "FP3D_ITEM" ) ) {
                    const size_t index = *static_cast<const size_t *>( payload->Data );
                    if( index < view.entries.size() ) {
                        submit( kind, index, destination, 0, tile, vehicle, pocket_index );
                    }
                }
                ImGui::EndDragDropTarget();
            }
        }
        void item_background( const ImVec2 &min, const ImVec2 &max, bool parent,
                              bool hovered, bool chosen ) const {
            ImDrawList *draw = ImGui::GetWindowDrawList();
            const float rounding = 3 * scale;
            const ImU32 fill = chosen ? palette::selected : hovered ? palette::hover :
                               parent ? palette::container : palette::item;
            draw->AddRectFilled( min, max, surface_color( fill ), rounding );
            if( chosen ) {
                draw->AddRect( min, max, palette::accent, rounding );
            }
            if( parent ) {
                draw->AddRectFilled( ImVec2( min.x + 2 * scale, min.y + 3 * scale ),
                                     ImVec2( min.x + 4 * scale, max.y - 3 * scale ),
                                     palette::accent, scale );
            }
        }


        SDL_Texture *inventory_icon( const item &object ) {
            const auto revision = fp3d_materials::revision();
            if( icon_revision != revision ) {
                icons.clear();
                icon_revision = revision;
            }
            const std::string variant = object.has_itype_variant() ? object.itype_variant().id : "";
            const std::string key = object.typeId().str() + variant;
            const auto [entry, added] = icons.try_emplace( key );
            if( added ) {
                fp3d_snapshot::sprite image;
                image.kind = fp3d_snapshot::sprite_kind::held_item;
                image.id = object.typeId().str();
                image.variant = variant;
                entry->second = fp3d_materials::item_icon( image );
            }
            return entry->second.get();
        }

        float indent_tree_row( int depth ) const {
            const float step = std::min( 20.f * scale, ImGui::GetContentRegionAvail().x / 21.f );
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + depth * step );
            return step;
        }

        void tree_guides( const ImVec2 &min, const ImVec2 &max, float step, bool has_next,
                          const std::vector<bool> &tracks, bool has_open_children ) const {
            ImDrawList *draw = ImGui::GetWindowDrawList();
            const float mid = ( min.y + max.y ) / 2;
            const float gap = ImGui::GetStyle().ItemSpacing.y / 2;
            const float root = min.x - tracks.size() * step;
            const auto branch = [&]( size_t level ) {
                return root + ( level - .55f ) * step;
            };
            const auto line = [&]( float x1, float y1, float x2, float y2 ) {
                draw->AddLine( ImVec2( x1, y1 ), ImVec2( x2, y2 ), palette::selected, 1.1f * scale );
            };
            for( size_t level = 1; level < tracks.size(); ++level ) {
                if( tracks[level] ) {
                    line( branch( level ), min.y - gap, branch( level ), max.y + gap );
                }
            }
            if( !tracks.empty() ) {
                const float x = branch( tracks.size() );
                line( x, min.y - gap, x, has_next ? max.y + gap : mid );
                line( x, mid, min.x, mid );
            }
            if( has_open_children ) {
                const float x = branch( tracks.size() + 1 );
                line( x, max.y, x, max.y + gap );
            }
        }

        void row_arrow( const ImVec2 &min, float center_y, bool expanded ) const {
            const float x = min.x + 12 * scale;
            const float r = 3.4f * scale;
            ImDrawList *draw = ImGui::GetWindowDrawList();
            if( expanded ) {
                draw->PathLineTo( ImVec2( x - r, center_y - r * .55f ) );
                draw->PathLineTo( ImVec2( x, center_y + r * .55f ) );
                draw->PathLineTo( ImVec2( x + r, center_y - r * .55f ) );
            } else {
                draw->PathLineTo( ImVec2( x - r * .55f, center_y - r ) );
                draw->PathLineTo( ImVec2( x + r * .55f, center_y ) );
                draw->PathLineTo( ImVec2( x - r * .55f, center_y + r ) );
            }
            draw->PathStroke( palette::accent, ImDrawFlags_None, 1.25f * scale );
        }

        void tree_row_label( const ImVec2 &min, const ImVec2 &max, float x, float center_y,
                             const std::string &name, const std::string &suffix,
                             const std::string &right, ImU32 tint,
                             const std::string &durability = {} ) const {
            ImDrawList *draw = ImGui::GetWindowDrawList();
            const float text_y = center_y - ImGui::GetFontSize() / 2;
            const float right_x = max.x - 8 * scale - ImGui::CalcTextSize( right.c_str() ).x;
            const bool show_right = !right.empty() && right_x >= x + 32 * scale;
            const float limit = show_right ? right_x - 8 * scale : max.x - 8 * scale;
            const auto damage = split_by_color( durability );
            float damage_width = 0.f;
            for( const auto &segment : damage ) {
                damage_width += ImGui::CalcTextSize( remove_color_tags( segment ).c_str() ).x;
            }
            const float width = limit - x - ImGui::CalcTextSize( suffix.c_str() ).x - damage_width;
            if( width > 1.f ) {
                const char *end = name.c_str();
                ImGui::GetFont()->CalcTextSizeA( ImGui::GetFontSize(), width, 0, name.c_str(), nullptr, &end );
                const std::string label = std::string( name.c_str(), end ) + suffix;
                const ImVec4 clip( min.x, min.y, max.x, max.y );
                draw->AddText( ImGui::GetFont(), ImGui::GetFontSize(), ImVec2( x, text_y ), tint,
                               label.c_str(), nullptr, 0, &clip );
                float damage_x = x + ImGui::CalcTextSize( label.c_str() ).x;
                for( const auto &segment : damage ) {
                    const auto tag = get_color_from_tag( segment, report_color_error::no );
                    const SDL_Color color = curses_color_to_SDL(
                                                tag.type == color_tag_parse_result::open_color_tag ? tag.color : c_light_gray );
                    const std::string glyphs = remove_color_tags( segment );
                    draw->AddText( ImGui::GetFont(), ImGui::GetFontSize(), ImVec2( damage_x, text_y ),
                                   IM_COL32( color.r, color.g, color.b, color.a ), glyphs.c_str(), nullptr, 0, &clip );
                    damage_x += ImGui::CalcTextSize( glyphs.c_str() ).x;
                }
            }
            if( show_right ) {
                draw->AddText( ImVec2( right_x, text_y ), palette::text, right.c_str() );
            }
        }

        size_t container_pocket_count( const item_location &owner ) const {
            return std::count_if( view.groups.begin(), view.groups.end(), [&]( const auto &group ) {
                return group.container == owner && group.pocket_index >= 0;
            } );
        }
        void item_card( size_t index, int depth = 0, bool show_contents = false,
                        bool has_next = false,
                        const std::vector<bool> &tracks = {} ) {
            const auto &entry = view.entries[index];
            auto loc = entry.location;
            if( !loc ) {
                return;
            }
            ImGui::PushID( static_cast<const void *>( &*loc ) );
            std::vector<const fp3d_inventory::group *> pockets;
            float capacity = 0.f;
            float used = 0.f;
            if( show_contents && loc->is_container() ) {
                for( const auto &group : view.groups ) {
                    if( group.container == loc && group.pocket_index >= 0 ) {
                        pockets.push_back( &group );
                        if( group.capacity_l > 0.f ) {
                            capacity += group.capacity_l;
                            used += group.used_l;
                        }
                    }
                }
            }
            const bool parent = !pockets.empty();
            const std::string tree_key = "fp3d_inventory_tree_open";
            bool expanded = parent && loc->get_var( tree_key,
                                             std::string( entry.nearby ? "1" : "0" ) ) == "1";
            const bool inline_pocket = pockets.size() == 1 && !pockets.front()->sealed &&
                                       loc->get_var( "fp3d_inventory_pocket_open_" +
                                                     std::to_string( pockets.front()->pocket_index ),
                                                     std::string( "1" ) ) != "0";
            const float line_height = std::max( ImGui::GetTextLineHeight() + 10 * scale, 30 * scale );
            const float height = show_contents ? line_height :
                                 48 * scale;
            const float step = show_contents ? indent_tree_row( depth ) : 0.f;
            bool clicked = ImGui::Selectable( "##item", selected.count( index ),
                                              ImGuiSelectableFlags_NoPadWithHalfSpacing,
                                              ImVec2( 0, height ) );
            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            const bool hovered = ImGui::IsItemHovered();
            if( parent && ImGui::IsItemClicked() && ImGui::GetMousePos().x <= min.x + 23 * scale ) {
                expanded = !expanded;
                loc->set_var( tree_key, std::string( expanded ? "1" : "0" ) );
                clicked = false;
            }
            if( ImGui::IsItemClicked( ImGuiMouseButton_Right ) ) {
                ImGui::OpenPopup( fp3d_ui::text( "Actions", "操作" ) );
            }
            const bool arrow = parent && ImGui::GetMousePos().x <= min.x + 23 * scale;
            if( ImGui::IsItemClicked() ) {
                double_click_row = ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) && !arrow ?
                                   std::optional<size_t>( index ) : std::nullopt;
            }
            const bool boxed = drawing_inventory_rows && marquee && marquee->Overlaps( ImRect( min, max ) ) &&
                               ImGui::IsItemVisible();
            if( boxed ) {
                marquee_selection.insert( index );
            }
            if( clicked && !marquee && !arrow ) {
                if( !ImGui::GetIO().KeyShift ) {
                    selected.clear();
                }
                if( !selected.erase( index ) ) {
                    selected.insert( index );
                }
                if( double_click_row == index && !ImGui::IsMouseDragPastThreshold( ImGuiMouseButton_Left ) ) {
                    const scoped_rng_restore preserve;
                    details_text = remove_color_tags( loc->info( true ) );
                    open_details = true;
                }
            }
            const bool has_children = expanded &&
                                      ( !inline_pocket || !pockets.front()->entries.empty() );
            if( ImGui::IsItemVisible() ) {
                item_background( min, max, parent, hovered,
                                 drawing_inventory_rows && marquee ?
                                 boxed || marquee_base.count( index ) != 0 : selected.count( index ) != 0 );
                if( show_contents ) {
                    tree_guides( min, max, step, has_next, tracks, has_children );
                }
                const float middle = min.y + ( show_contents ? line_height : height ) / 2;
                if( parent ) {
                    row_arrow( min, middle, expanded );
                }
                const float icon_size = ( show_contents ? 22 : 36 ) * scale;
                const float icon_x = min.x + ( parent ? 23 : 7 ) * scale;
                if( SDL_Texture *icon = inventory_icon( *loc ) ) {
                    const float icon_y = middle - icon_size / 2;
                    ImGui::GetWindowDrawList()->AddImage( reinterpret_cast<ImTextureID>( icon ),
                            ImVec2( icon_x, icon_y ), ImVec2( icon_x + icon_size, icon_y + icon_size ) );
                }
                std::string suffix;
                if( loc->count() > 1 ) {
                    suffix = " × " + std::to_string( loc->count() );
                }
                tree_row_label( min, max, icon_x + icon_size + 5 * scale, middle, equipment_name( *loc ),
                                suffix, capacity > 0 ? string_format( "%.1f / %.1f L", used, capacity ) : "",
                                parent ? palette::heading : palette::text,
                                " " + loc->damage_indicator() + loc->degradation_symbol() );

            }
            if( hovered && !marquee ) {
                ImGui::BeginTooltip();
                ImGui::TextWrapped( "%s", entry.name.c_str() );
                ImGui::Text( "%.2f kg / %.2f L", entry.weight_kg, entry.volume_l );
                ImGui::TextWrapped( fp3d_ui::text( "Location: %s", "位置：%s" ), entry.group.c_str() );
                ImGui::Text( fp3d_ui::text( "Quantity %d / Damage level %d", "数量 %d / 损坏等级 %d" ), loc->count(), loc->damage_level() );
                ImGui::EndTooltip();
            }
            if( !( drawing_inventory_rows && marquee_origin ) && ImGui::BeginDragDropSource() ) {
                ImGui::SetDragDropPayload( "FP3D_ITEM", &index, sizeof( index ) );
                if( selected.count( index ) && selected.size() > 1 ) {
                    ImGui::Text( fp3d_ui::text( "%zu items selected", "已选 %zu 件物品" ), selected.size() );
                } else {
                    ImGui::TextWrapped( "%s", entry.name.c_str() );
                }
                ImGui::EndDragDropSource();
            }
            if( inline_pocket ) {
                target( fp3d_inventory::operation_kind::insert, loc, std::nullopt, false,
                        pockets.front()->pocket_index );
            }
            if( ImGui::BeginPopup( fp3d_ui::text( "Actions", "操作" ) ) ) {
                using kind = fp3d_inventory::operation_kind;
                ImGui::TextWrapped( "%s", entry.name.c_str() );
                ImGui::Separator();
                if( ImGui::MenuItem( fp3d_ui::text( "View full details", "查看完整详情" ) ) ) {
                    details_text = remove_color_tags( loc->info( true ) );
                    open_details = true;
                }
                if( ImGui::IsWindowAppearing() ) {
                    popup_quantity = 1;
                }
                if( loc->count() > 1 ) {
                    ImGui::SetNextItemWidth( 120 * scale );
                    ImGui::InputInt( fp3d_ui::text( "Quantity", "数量" ), &popup_quantity );
                    popup_quantity = std::clamp( popup_quantity, 1, loc->count() );
                }
                if( entry.nearby && ImGui::MenuItem( fp3d_ui::text( "Pick up", "拿取" ) ) ) {
                    submit( kind::pickup, index, {}, popup_quantity );
                }
                if( loc.held_by( you ) && ImGui::MenuItem( fp3d_ui::text( "Drop at your feet", "放到脚下" ) ) ) {
                    submit( kind::drop, index, {}, popup_quantity );
                }
                if( you.can_wield( *loc ).success() && ImGui::MenuItem( fp3d_ui::text( "Wield", "持握" ) ) ) {
                    submit( kind::wield, index );
                }
                if( loc->is_armor() && !you.is_worn( *loc ) && you.can_wear( *loc ).success() &&
                    ImGui::MenuItem( fp3d_ui::text( "Wear", "穿戴" ) ) ) {
                    submit( kind::wear, index );
                }
                if( you.is_worn( *loc ) && you.can_takeoff( *loc ).success() && ImGui::MenuItem( fp3d_ui::text( "Take off", "脱下" ) ) ) {
                    submit( kind::takeoff, index );
                }
                if( loc.held_by( you ) && ImGui::BeginMenu( fp3d_ui::text( "Add to hotbar (number keys quick-wield)", "加入快捷栏（数字键切换手持）" ) ) ) {
                    for( int slot = 0; slot < 8; ++slot ) {
                        if( ImGui::MenuItem( std::to_string( slot + 1 ).c_str() ) ) {
                            fp3d_inventory::assign_slot( slot, loc );
                        }
                    }
                    ImGui::EndMenu();
                }
                if( ImGui::BeginMenu( fp3d_ui::text( "Move to nearby source", "移动到附近来源" ) ) ) {
                    for( size_t i = 0; i < view.groups.size(); ++i ) {
                        const auto &group = view.groups[i];
                        if( !group.tile ) {
                            continue;
                        }
                        ImGui::PushID( static_cast<int>( i ) );
                        if( ImGui::MenuItem( group.name.c_str() ) ) {
                            submit( kind::place, index, {}, popup_quantity, group.tile, group.vehicle );
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndMenu();
                }
                if( ImGui::MenuItem( fp3d_ui::text( "Use…", "使用…" ) ) ) {
                    use_item = loc;
                    item_uses = fp3d_inventory::use_options( loc, you, here );
                    open_use = true;
                }
                ImGui::EndPopup();
            }
            if( expanded && depth < 15 ) {
                auto child_tracks = tracks;
                child_tracks.push_back( has_next );
                if( inline_pocket ) {
                    pocket_items( *pockets.front(), depth + 1, child_tracks );
                } else {
                    for( size_t i = 0; i < pockets.size(); ++i ) {
                        pocket_row( *pockets[i], depth + 1, i + 1 < pockets.size(), child_tracks );
                    }
                }
            }
            ImGui::PopID();
        }

        void pocket_items( const fp3d_inventory::group &pocket, int depth,
                           const std::vector<bool> &tracks ) {
            for( size_t i = 0; i < pocket.entries.size(); ++i ) {
                item_card( pocket.entries[i], depth, true, i + 1 < pocket.entries.size(), tracks );
            }
        }

        void pocket_row( const fp3d_inventory::group &group, int depth, bool has_next,
                         const std::vector<bool> &tracks ) {
            ImGui::PushID( group.pocket_index );
            const std::string key = "fp3d_inventory_pocket_open_" + std::to_string( group.pocket_index );
            item_location owner = group.container;
            bool expanded = owner->get_var( key, std::string( group.nearby ? "1" : "0" ) ) == "1";
            const ImVec2 group_min = ImGui::GetCursorScreenPos();
            const float group_width = ImGui::GetContentRegionAvail().x;
            ImGui::BeginGroup();
            const float step = indent_tree_row( depth );
            const float height = std::max( ImGui::GetTextLineHeight() + 10 * scale, 30 * scale );
            if( ImGui::Selectable( "##pocket", false, ImGuiSelectableFlags_NoPadWithHalfSpacing,
                                   ImVec2( 0, height ) ) && !marquee ) {
                expanded = !expanded;
                owner->set_var( key, std::string( expanded ? "1" : "0" ) );
            }
            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            const float middle = ( min.y + max.y ) / 2;
            item_background( min, max, true, ImGui::IsItemHovered(), false );
            tree_guides( min, max, step, has_next, tracks, expanded && !group.entries.empty() );
            row_arrow( min, middle, expanded );
            const size_t prefix = group.name.find( fp3d_ui::text( " / Pocket ", " / 口袋 " ) );
            const std::string label = prefix == std::string::npos ? group.name : group.name.substr( prefix + 3 );
            tree_row_label( min, max, min.x + 23 * scale, middle, label,
                            group.entries.empty() ? fp3d_ui::text( " · Empty", " · 空" ) : "",
                            group.capacity_l > 0 ? string_format( "%.1f / %.1f L", group.used_l,
                                    group.capacity_l ) : "", palette::heading );
            if( ImGui::IsItemHovered() ) {
                ImGui::SetTooltip( fp3d_ui::text( "%s\nDrop items into this pocket.", "%s\n可拖入此口袋" ), label.c_str() );
            }
            target( fp3d_inventory::operation_kind::insert, group.container, std::nullopt, false,
                    group.pocket_index );
            if( expanded ) {
                auto child_tracks = tracks;
                child_tracks.push_back( has_next );
                pocket_items( group, depth + 1, child_tracks );
            }
            ImGui::EndGroup();
            const ImVec2 group_max( group_min.x + group_width, ImGui::GetItemRectMax().y );
            if( ImGui::BeginDragDropTargetCustom( ImRect( group_min, group_max ),
                                                 ImGui::GetID( "pocket_drop" ) ) ) {
                if( const auto *payload = ImGui::AcceptDragDropPayload( "FP3D_ITEM" ) ) {
                    const size_t index = *static_cast<const size_t *>( payload->Data );
                    if( index < view.entries.size() ) {
                        submit( fp3d_inventory::operation_kind::insert, index, group.container, 0,
                                std::nullopt, false, group.pocket_index );
                    }
                }
                ImGui::EndDragDropTarget();
            }
            ImGui::PopID();
        }

        void refresh_pickup_sources() {
            const pickup_source old = pickup_sources.empty() ? pickup_source{} :
                                      pickup_sources[pickup_source_index];
            const auto tile = pickup_target ? here.get_bub( *pickup_target ) : you.pos_bub( here );
            pickup_sources = { { fp3d_ui::text( "Ground", "地面" ), here.ter( tile ).id().str(), std::nullopt, std::nullopt } };
            for( size_t i = 0; i < view.groups.size(); ++i ) {
                const auto &group = view.groups[i];
                if( !group.tile || ( pickup_target && group.tile != pickup_target ) ) {
                    continue;
                }
                if( group.source_sprite.empty() ) {
                    if( pickup_target ) {
                        pickup_sources.front().group = i;
                    }
                } else {
                    pickup_sources.push_back( { group.name, group.source_sprite, i, group.tile } );
                }
            }
            const auto found = std::find_if( std::next( pickup_sources.begin() ), pickup_sources.end(),
            [&]( const auto &source ) {
                return !old.sprite.empty() && source.sprite == old.sprite && source.tile == old.tile;
            } );
            pickup_source_index = found == pickup_sources.end() ? 0 :
                                  static_cast<size_t>( found - pickup_sources.begin() );
            update_pickup_highlight();
        }

        void update_pickup_highlight() const {
            update_player_pose();
            using highlight = fp3d_compositor::pickup_highlight;
            if( pickup_source_index == 0 || !fp3d_compositor::view_3d() ) {
                fp3d_compositor::set_pickup_highlight( std::nullopt );
                return;
            }
            const auto &source = pickup_sources[pickup_source_index];
            fp3d_compositor::set_pickup_highlight( highlight{
                view.groups[*source.group].vehicle ? highlight::kind::vehicle : highlight::kind::furniture,
                *source.tile, source.sprite, {} } );
        }

        void update_player_pose() const {
            if( !showing_panel ) {
                return;
            }
            if( pickup_mode ) {
                const auto &source = pickup_sources[pickup_source_index];
                const bool cargo = source.group && view.groups[*source.group].vehicle;
                fp3d_compositor::set_player_panel_pose( false,
                        source.tile.value_or( pickup_target.value_or( you.pos_abs() ) ), cargo );
            } else {
                fp3d_compositor::set_player_panel_pose( thinking_pose );
            }
        }

        void set_inventory_font_scale() const {
            const auto *parent = ImGui::GetCurrentWindow()->ParentWindow;
            ImGui::SetWindowFontScale( scale / ( parent ? parent->FontWindowScale : 1.f ) );
        }

        ImVec2 inventory_popup_size( const std::vector<std::string> &text,
                                    const std::vector<std::string> &buttons,
                                    float min_width, float max_width,
                                    float body_extra, float max_button_height ) const {
            const ImGuiStyle &style = ImGui::GetStyle();
            const ImVec2 screen = ImGui::GetMainViewport()->WorkSize;
            const float width_limit = std::max( 1.f, std::min( max_width * scale, screen.x * .85f ) );
            const float height_limit = std::max( 1.f, screen.y * .85f );
            float natural_width = std::min( min_width * scale, width_limit );
            const float padding = 2 * style.WindowPadding.x + style.ScrollbarSize + 2;
            for( const std::string &line : text ) {
                natural_width = std::max( natural_width, ImGui::CalcTextSize( line.c_str() ).x + padding );
            }
            for( const std::string &label : buttons ) {
                natural_width = std::max( natural_width, ImGui::CalcTextSize( label.c_str() ).x +
                                          2 * style.FramePadding.x + padding );
            }
            const float width = std::min( width_limit, natural_width );
            const float wrap = std::max( 1.f, width - padding );
            float height = ImGui::GetFrameHeight() + 2 * style.WindowPadding.y + body_extra;
            for( const std::string &line : text ) {
                height += ImGui::CalcTextSize( line.c_str(), nullptr, false, wrap ).y +
                          style.ItemSpacing.y;
            }
            for( size_t i = 0; i < buttons.size(); ++i ) {
                height += std::max( ImGui::GetFrameHeight(), max_button_height ) + style.ItemSpacing.y;
            }
            return ImVec2( std::ceil( width ), std::ceil( std::min( height, height_limit ) ) );
        }

        void place_inventory_popup( const ImVec2 &dimensions ) const {
            ImGui::SetNextWindowSize( dimensions, ImGuiCond_Always );
            ImGui::SetNextWindowPos( ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                                     ImVec2( .5f, .5f ) );
        }

        void pickup_source_buttons() {
            const float edge = 44.f * scale;
            const float ground_width = pickup_sources.empty() ? edge :
                                       std::max( edge, ImGui::CalcTextSize( pickup_sources.front().name.c_str() ).x +
                                                 2 * ImGui::GetStyle().FramePadding.x );
            const float stride = edge + ImGui::GetStyle().ItemSpacing.x;
            const bool overflows = pickup_sources.size() * stride - ImGui::GetStyle().ItemSpacing.x +
                                   ground_width - edge > ImGui::GetContentRegionAvail().x;
            ImGui::BeginChild( "##拾取来源", ImVec2( 0, edge + 4 +
                               ( overflows ? ImGui::GetStyle().ScrollbarSize : 0.f ) ),
                               false, ImGuiWindowFlags_HorizontalScrollbar );
            set_inventory_font_scale();
            for( size_t i = 0; i < pickup_sources.size(); ++i ) {
                if( i > 0 ) {
                    ImGui::SameLine();
                }
                ImGui::PushID( static_cast<int>( i ) );
                const auto &source = pickup_sources[i];
                const float width = i == 0 ? ground_width : edge;
                const bool pressed = ImGui::InvisibleButton( "##来源", ImVec2( width, edge ) );
                if( pressed && i != pickup_source_index ) {
                    pickup_source_index = i;
                    pickup_source_changed = true;
                    selected.clear();
                    marquee_origin.reset();
                    update_pickup_highlight();
                }
                const ImVec2 min = ImGui::GetItemRectMin();
                const ImVec2 max = ImGui::GetItemRectMax();
                item_background( min, max, false, ImGui::IsItemHovered(), i == pickup_source_index );
                auto [it, inserted] = pickup_icons.try_emplace( source.sprite );
                if( inserted ) {
                    it->second = fp3d_materials::tileset_icon( source.sprite );
                }
                SDL_Texture *icon = it->second.get();
                if( icon ) {
                    const float inset = ( width - edge ) / 2 + 4;
                    ImGui::GetWindowDrawList()->AddImage( reinterpret_cast<ImTextureID>( icon ),
                            ImVec2( min.x + inset, min.y + 4 ), ImVec2( max.x - inset, max.y - 4 ) );
                } else {
                    const std::string label = i == 0 ? source.name :
                                              utf8_wrapper( source.name ).substr( 0, 2 ).str();
                    const ImVec2 text_size = ImGui::CalcTextSize( label.c_str() );
                    ImGui::GetWindowDrawList()->AddText( ImVec2( min.x + ( width - text_size.x ) / 2,
                            min.y + ( edge - text_size.y ) / 2 ), palette::text, label.c_str() );
                }
                if( source.group ) {
                    const auto &group = view.groups[*source.group];
                    target( fp3d_inventory::operation_kind::place, {}, group.tile, group.vehicle );
                    ImGui::SetItemTooltip( fp3d_ui::text( "%s\nDrop items to transfer them here.", "%s\n拖入物品以转移到这里。" ), source.name.c_str() );
                } else {
                    ImGui::SetItemTooltip( "%s", source.name.c_str() );
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
        }

        void begin_inventory_selection() {
            drawing_inventory_rows = true;
            marquee.reset();
            marquee_selection.clear();
            if( marquee_origin && marquee_window == ImGui::GetCurrentWindow()->ID &&
                ( ImGui::IsMouseDragging( ImGuiMouseButton_Left ) ||
                                    ImGui::IsMouseReleased( ImGuiMouseButton_Left ) ) ) {
                const ImVec2 cursor = ImGui::GetMousePos();
                if( std::hypot( cursor.x - marquee_origin->x, cursor.y - marquee_origin->y ) >=
                    ImGui::GetIO().MouseDragThreshold ) {
                    const ImVec2 low = ImMin( *marquee_origin, cursor );
                    ImVec2 high = ImMax( *marquee_origin, cursor );
                    high.x = std::max( high.x, low.x + 1 );
                    high.y = std::max( high.y, low.y + 1 );
                    marquee.emplace( low, high );
                    marquee->ClipWith( ImGui::GetCurrentWindow()->ClipRect );
                }
            }
        }

        void end_inventory_selection( const ImVec2 &list_top ) {
            ImGuiWindow *window = ImGui::GetCurrentWindow();
            if( !marquee_origin && ImGui::IsMouseClicked( ImGuiMouseButton_Left ) &&
                ImGui::IsWindowHovered() && GImGui->HoveredId == 0 &&
                window->ClipRect.Contains( ImGui::GetMousePos() ) && ImGui::GetMousePos().y >= list_top.y ) {
                marquee_origin = ImGui::GetMousePos();
                marquee_window = window->ID;
                marquee_base = ImGui::GetIO().KeyShift ? selected : std::set<size_t>{};
            }
            if( marquee ) {
                window->DrawList->AddRectFilled( marquee->Min, marquee->Max,
                                                ( palette::accent & 0x00ffffff ) | 0x28000000 );
                window->DrawList->AddRect( marquee->Min, marquee->Max, palette::accent );
                selected = marquee_base;
                selected.insert( marquee_selection.begin(), marquee_selection.end() );
            }
            marquee.reset();
            drawing_inventory_rows = false;
        }

        void groups( bool nearby ) {
            auto &search = nearby ? near_search : mine_search;
            auto &category = nearby ? near_category : mine_category;
            ImGui::PushID( nearby ? "near" : "mine" );
            if( !nearby ) {
                const double carried = units::to_gram( you.weight_carried() ) / 1000.0;
                const double capacity = units::to_gram( you.weight_capacity() ) / 1000.0;
                const auto progress = palette::carried_weight( carried, capacity );
                const std::string weight = string_format( "%.1f / %.1f kg", carried, capacity );
                const ImVec2 min = ImGui::GetCursorScreenPos();
                const float width = std::max( 1.f, ImGui::GetContentRegionAvail().x );
                const float text_height = ImGui::GetFrameHeight() + 3 * scale;
                const float bar_height = std::max( 4.f, 5 * scale );
                const ImVec2 max( min.x + width, min.y + text_height + bar_height + 6 * scale );
                auto *draw = ImGui::GetWindowDrawList();
                draw->AddRectFilled( min, max, surface_color( palette::item ), 4 * scale );
                tree_row_label( min, max, min.x + 9 * scale, min.y + text_height / 2,
                                fp3d_ui::text( "Carried Items / Inventory", "携带物品 / 背包" ), "", weight, palette::heading );
                const float inset = std::min( 8 * scale, ( width - 1 ) / 2 );
                const ImVec2 bar_min( min.x + inset, min.y + text_height );
                const ImVec2 bar_max( max.x - inset, bar_min.y + bar_height );
                draw->AddRectFilled( bar_min, bar_max, surface_color( palette::background ), bar_height / 2 );
                const float fill_width = ( bar_max.x - bar_min.x ) * progress.fill;
                if( fill_width >= 1.f ) {
                    draw->AddRectFilled( bar_min, ImVec2( bar_min.x + fill_width, bar_max.y ),
                                         progress.tint, std::min( bar_height, fill_width ) / 2 );
                }
                ImGui::Dummy( ImVec2( width, max.y - min.y ) );
            }
            const bool pickup = nearby;
            if( pickup ) {
                update_pickup_highlight();
                pickup_source_buttons();
            }
            const float filter_width = ImGui::GetContentRegionAvail().x;
            const bool inline_filters = pickup && filter_width >= 245 * scale;
            if( inline_filters ) {
                ImGui::SetNextItemWidth( filter_width * .54f );
                ImGui::InputTextWithHint( "##搜索", fp3d_ui::text( "Search", "搜索" ), &search );
                ImGui::SameLine();
                ImGui::SetNextItemWidth( -1 );
            } else {
                ImGui::InputText( fp3d_ui::text( "Search", "搜索" ), &search );
            }
            ImGui::Combo( inline_filters ? "##分类" : fp3d_ui::text( "Category", "分类" ), &category,
                          fp3d_ui::text( "All\0Weapons\0Ammo\0Food\0Medical\0Clothing\0Bags & Containers\0Tools\0Other\0", "全部\0武器\0弹药\0食品\0医疗\0衣物\0背包/容器\0工具\0其它\0" ) );
            if( pickup ) {
                if( pickup_source_changed ) {
                    ImGui::SetNextWindowScroll( ImVec2( 0, 0 ) );
                    pickup_source_changed = false;
                }
                ImGui::BeginChild( "##拾取列表", ImVec2( 0, 0 ) );
                set_inventory_font_scale();
            }
            const ImVec2 list_top = ImGui::GetCursorScreenPos();
            begin_inventory_selection();
            if( pickup ) {
                const auto &source = pickup_sources[pickup_source_index];
                if( pickup_target && !source.group ) {
                    ImGui::TextDisabled( fp3d_ui::text( "There is no separate pile on the ground.", "地面没有独立的物品堆。" ) );
                }
            }
            for( size_t group_index = 0; group_index < view.groups.size(); ++group_index ) {
                const auto &group = view.groups[group_index];
                const bool show_source = !pickup ||
                                         ( ( pickup_source_index == 0 && !pickup_target ) ?
                                             group.source_sprite.empty() && ( !group.entries.empty() ||
                                                     ImGui::IsDragDropActive() ) :
                                             pickup_sources[pickup_source_index].group == group_index );
                if( group.nearby != nearby || group.pocket_index >= 0 ||
                    !show_source ) {
                    continue;
                }
                ImGui::PushID( static_cast<int>( group_index ) );
                const ImVec2 group_min = ImGui::GetCursorScreenPos();
                const float group_width = ImGui::GetContentRegionAvail().x;
                // The inventory's top-level section should stay visible on a
                // fresh character; a manual collapse is saved with the avatar.
                if( !nearby ) {
                    const diag_value *saved = you.maybe_get_value( "fp3d_inventory_group_open" );
                    const bool open = !saved || saved->str() != "0";
                    ImGui::SetNextItemOpen( open, ImGuiCond_Always );
                }
                const bool expanded = ImGui::CollapsingHeader( nearby ? group.name.c_str() : fp3d_ui::text( "Carried Containers", "随身容器" ),
                                      nearby ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None );
                if( !nearby && ImGui::IsItemToggledOpen() ) {
                    you.set_value( "fp3d_inventory_group_open", std::string( expanded ? "1" : "0" ) );
                }
                if( group.container ) {
                    target( fp3d_inventory::operation_kind::insert, group.container, std::nullopt, false,
                            group.pocket_index );
                }
                if( group.container && ImGui::IsItemHovered() ) {
                    ImGui::SetTooltip( fp3d_ui::text( "%s\nItems dropped here only go into this pocket. Overflow will not move to another pocket.", "%s\n拖入此分组时只使用这个口袋；空间不足不会改放其他口袋。" ),
                                       group.name.c_str() );
                }
                if( group.tile ) {
                    target( fp3d_inventory::operation_kind::place, {}, group.tile, group.vehicle );
                }
                if( !expanded ) {
                    ImGui::PopID();
                    continue;
                }
                if( group.capacity_l > 0 ) {
                    ImGui::Text( "%.2f / %.2f L", group.used_l, group.capacity_l );
                }
                if( group.container ) {
                    ImGui::Text( fp3d_ui::text( "Weight %.2f / %.2f kg", "重量 %.2f / %.2f kg" ), group.used_kg, group.capacity_kg );
                    if( group.max_length_cm > 0 ) {
                        ImGui::Text( fp3d_ui::text( "Maximum length %.0f cm", "最长 %.0f cm" ), group.max_length_cm );
                    }
                    if( group.sealed ) {
                        ImGui::TextDisabled( fp3d_ui::text( "Sealed", "已密封" ) );
                    }
                }
                std::vector<size_t> indices;
                for( size_t index : group.entries ) {
                    const auto &entry = view.entries[index];
                    if( !nearby && entry.equipped && container_pocket_count( entry.location ) == 0 ) {
                        continue;
                    }
                    if( ( category == 0 || entry.category == category ) &&
                        lcmatch( entry.name, search ) ) {
                        indices.push_back( index );
                    }
                }
                std::stable_sort( indices.begin(), indices.end(), [&]( size_t a, size_t b ) {
                    if( sort_order == 1 ) {
                        return view.entries[a].weight_kg > view.entries[b].weight_kg;
                    }
                    if( sort_order == 2 ) {
                        return view.entries[a].volume_l > view.entries[b].volume_l;
                    }
                    return view.entries[a].name < view.entries[b].name;
                } );
                // A single vertical list keeps container, pocket and leaf branches aligned.
                for( size_t i = 0; i < indices.size(); ++i ) {
                item_card( indices[i], 0, true, i + 1 < indices.size() );
                }
                if( nearby && !indices.empty() && yellow_small_button( fp3d_ui::text( "Pick up all items in this group", "拿取本组全部物品" ) ) ) {
                    fp3d_inventory::operation action;
                    action.kind = fp3d_inventory::operation_kind::pickup;
                    for( size_t id : indices ) {
                        const auto loc = view.entries[id].location;
                        if( loc ) {
                            action.items.emplace_back( loc, loc->count() );
                        }
                    }
                    result = std::move( action );
                }
                if( indices.empty() ) {
                    ImGui::TextDisabled( fp3d_ui::text( "No matching items", "没有匹配物品" ) );
                }
                // Include the header, item grid and remaining space in its last row.
                const ImVec2 group_max( group_min.x + group_width,
                                        std::max( ImGui::GetCursorScreenPos().y, ImGui::GetItemRectMax().y ) );
                if( group.tile && ImGui::BeginDragDropTargetCustom( ImRect( group_min, group_max ),
                        ImGui::GetID( "source_drop" ) ) ) {
                    if( const auto *payload = ImGui::AcceptDragDropPayload( "FP3D_ITEM" ) ) {
                        const size_t index = *static_cast<const size_t *>( payload->Data );
                        if( index < view.entries.size() ) {
                            submit( fp3d_inventory::operation_kind::place, index, {}, 0, group.tile, group.vehicle );
                        }
                    }
                    ImGui::EndDragDropTarget();
                }
                ImGui::PopID();
            }
            end_inventory_selection( list_top );
            if( pickup ) {
                const auto chosen = std::find_if( selected.begin(), selected.end(), [&]( size_t index ) {
                    return view.entries[index].nearby;
                } );
                if( chosen != selected.end() && yellow_small_button( fp3d_ui::text( "Pick up selected items", "拿取选中的物品" ) ) ) {
                    submit( fp3d_inventory::operation_kind::pickup, *chosen );
                }
                ImGui::EndChild();
            }
            ImGui::PopID();
        }
        void inventory_page() {
            const float height = std::max( 80.f, ImGui::GetContentRegionAvail().y -
                                            ( pickup_mode ? 0.f : ImGui::GetFrameHeightWithSpacing() ) -
                                            2 * ImGui::GetTextLineHeightWithSpacing() );
            const float width = ImGui::GetContentRegionAvail().x;
            const bool narrow = width < 850 * scale;
            ImGui::BeginChild( fp3d_ui::text( "Equipment", "装备" ), ImVec2( width * ( narrow ? .36f : .27f ), height ), true );
            set_inventory_font_scale();
            palette::title( fp3d_ui::text( "Character Equipment", "人物装备" ) );
            ImGui::SetNextItemWidth( -1 );
            ImGui::Combo( "##装备分类", &side_page, fp3d_ui::text( "Equipment\0Clothing\0Body\0More\0", "装备\0衣物\0身体\0更多\0" ) );
            if( side_page == 2 ) {
                for( const auto &part : you.get_all_body_parts() ) {
                    ImGui::TextWrapped( "%s %s", body_part_name( part ).c_str(),
                                        fp3d_hud::health_text( you, part ).c_str() );
                }
            } else if( side_page == 3 ) {
                compatible( ACTION_ADVANCEDINV, fp3d_ui::text( "Advanced Inventory", "高级物品管理" ) );
                compatible( ACTION_INVENTORY, fp3d_ui::text( "Classic Inventory", "原版背包" ) );
                compatible( ACTION_KEYBINDINGS, fp3d_ui::text( "Controls", "操作设置" ) );
            } else {
                gear();
            }
            ImGui::EndChild();
            ImGui::SameLine();
            const float rest = ImGui::GetContentRegionAvail().x;
            const float gap = ImGui::GetStyle().ItemSpacing.x;
            ImGui::BeginChild( fp3d_ui::text( "My Items", "我的物品" ), ImVec2( narrow ? rest : ( rest - gap ) / 2, height ), true );
            set_inventory_font_scale();
            if( narrow ) {
                if( ImGui::BeginTabBar( "##物品来源" ) ) {
                    if( ImGui::BeginTabItem( fp3d_ui::text( "My Items", "我的物品" ), nullptr,
                                             small_tab == 1 ? ImGuiTabItemFlags_SetSelected : 0 ) ) {
                        groups( false );
                        ImGui::EndTabItem();
                    }
                    if( ImGui::BeginTabItem( pickup_mode ? fp3d_ui::text( "Pickup Target", "拾取目标" ) : fp3d_ui::text( "Nearby Items", "附近物品" ), nullptr,
                                             small_tab == 2 ? ImGuiTabItemFlags_SetSelected : 0 ) ) {
                        groups( true );
                        ImGui::EndTabItem();
                    }
                    small_tab = 0;
                    ImGui::EndTabBar();
                }
            } else {
                groups( false );
            }
            ImGui::EndChild();
            if( !narrow ) {
                ImGui::SameLine();
                ImGui::BeginChild( fp3d_ui::text( "Nearby Items", "附近物品" ), ImVec2( 0, height ), true );
                set_inventory_font_scale();
                palette::title( pickup_mode ? fp3d_ui::text( "Pickup Target", "拾取目标" ) : fp3d_ui::text( "Nearby Items", "附近物品" ) );
                groups( true );
                ImGui::EndChild();
            }
            if( !ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
                marquee_origin.reset();
            }
            if( !pickup_target ) {
                yellow_button( fp3d_ui::text( "Drag here to drop at your feet", "拖到这里放到脚下" ) );
                target( fp3d_inventory::operation_kind::drop );
            }
        }

        void body_equipment() {
            using namespace fp3d_body_figure;
            const float available = ImGui::GetContentRegionAvail().x;
            if( available > 0 ) {
                const float icon_scale = std::min( .8f * scale, available / width );
                const ImVec2 start = ImGui::GetCursorScreenPos();
                const float left = start.x + ( available - width * icon_scale ) * .5f;
                const auto screen_pos = [&]( const point &p ) {
                    return ImVec2( left + p.x * icon_scale, start.y + p.y * icon_scale );
                };
                ImDrawList *draw = ImGui::GetWindowDrawList();
                ImGui::BeginGroup();
                for( const auto &region : regions ) {
                    const bodypart_str_id part( region.id );
                    const bool present = you.get_body().count( part ) != 0;
                    bool hovered = false;
                    if( present ) {
                        const ImVec2 min = screen_pos( region.hit_min );
                        const ImVec2 max = screen_pos( region.hit_max );
                        ImGui::SetCursorScreenPos( min );
                        if( ImGui::InvisibleButton( region.id, ImVec2( max.x - min.x, max.y - min.y ),
                                                    ImGuiButtonFlags_EnableNav ) ) {
                            gear_part = region.id;
                        }
                        target( fp3d_inventory::operation_kind::wear );
                        hovered = ImGui::IsItemHovered() || ImGui::IsItemFocused();
                        if( ImGui::IsItemHovered() ) {
                            ImGui::SetTooltip( fp3d_ui::text( "%s  %d/%d\nClick to filter · Drag to wear", "%s  %d/%d\n点击筛选 · 拖放穿戴" ), body_part_name( part.id() ).c_str(),
                                               you.get_part_hp_cur( part.id() ), you.get_part_hp_max( part.id() ) );
                        }
                    }
                    const ImU32 tint = present && you.get_part_hp_max( part.id() ) > 0 ?
                                       health_tint( static_cast<float>( you.get_part_hp_cur( part.id() ) ) /
                                                    you.get_part_hp_max( part.id() ) ) : palette::item;
                    const bool selected = present && gear_part == region.id;
                    std::vector<ImVec2> polygon;
                    polygon.reserve( region.outline.size() );
                    for( const point &p : region.outline ) {
                        polygon.push_back( screen_pos( p ) );
                    }
                    const int vertices = static_cast<int>( polygon.size() );
                    draw->AddConcavePolyFilled( polygon.data(), vertices,
                                                hovered || selected ? palette::hover : palette::container );
                    draw->AddPolyline( polygon.data(), vertices,
                                       selected ? palette::accent : tint,
                                       ImDrawFlags_Closed, selected ? 2.0f : 1.0f );
                }
                ImGui::SetCursorScreenPos( start );
                ImGui::Dummy( ImVec2( available, height * icon_scale ) );
                ImGui::EndGroup();
            }
            coverage_filter();
        }

        void coverage_filter() {
            const auto selected = gear_part.empty() ? fp3d_ui::text( "Whole Body", "全身" ) : body_part_name( bodypart_str_id(
                                      gear_part ).id() );
            ImGui::TextUnformatted( fp3d_ui::text( "Coverage", "覆盖部位" ) );
            ImGui::SetNextItemWidth( -1 );
            if( ImGui::BeginCombo( "##coverage", selected.c_str() ) ) {
                if( ImGui::Selectable( fp3d_ui::text( "Whole Body", "全身" ), gear_part.empty() ) ) {
                    gear_part.clear();
                }
                for( const auto &part : you.get_all_body_parts() ) {
                    if( ImGui::Selectable( body_part_name( part ).c_str(), gear_part == part.id().str() ) ) {
                        gear_part = part.id().str();
                    }
                }
                ImGui::EndCombo();
            }
        }
        void gear() {
            if( side_page != 1 ) {
                ImGui::TextUnformatted( fp3d_ui::text( "Main Hand / Both Hands", "主手 / 双手" ) );
                yellow_button( fp3d_ui::text( "Drag here to wield", "拖到这里持握" ), ImVec2( -1, 38 * scale ) );
                target( fp3d_inventory::operation_kind::wield );
                for( size_t i = 0; i < view.entries.size(); ++i ) {
                    const auto &entry = view.entries[i];
                    if( entry.equipped && entry.location && !you.is_worn( *entry.location ) ) {
                        item_card( i );
                    }
                }
            }
            ImGui::TextUnformatted( fp3d_ui::text( "Clothing and Layers", "衣物与穿戴层" ) );
            body_equipment();
            yellow_button( fp3d_ui::text( "Drag here to wear", "拖到这里穿戴" ), ImVec2( -1, 38 * scale ) );
            target( fp3d_inventory::operation_kind::wear );
            bool any = false;
            for( size_t i = 0; i < view.entries.size(); ++i ) {
                const auto &entry = view.entries[i];
                if( !entry.equipped || !entry.location || !you.is_worn( *entry.location ) ||
                    ( !gear_part.empty() && !entry.location->covers( bodypart_str_id( gear_part ).id() ) ) ) {
                    continue;
                }
                any = true;
                item_card( i );
            }
            if( !any ) {
                ImGui::TextDisabled( fp3d_ui::text( "Nothing worn on this body part", "此部位没有穿戴物品" ) );
            }
            ImGui::Separator();
            ImGui::Text( fp3d_ui::text( "Carry weight %.1f / %.1f kg", "携带 %.1f / %.1f kg" ), units::to_gram( you.weight_carried() ) / 1000.0,
                         units::to_gram( you.weight_capacity() ) / 1000.0 );
            ImGui::Text( fp3d_ui::text( "Stamina %s", "耐力 %s" ), fp3d_hud::stamina_text( you ).c_str() );
        }
        void map_details() {
            ImGui::TextUnformatted( fp3d_ui::text( "Selected Location", "选中位置" ) );
            const auto selected = std::find_if( map_view.cells.begin(), map_view.cells.end(),
            [&]( const auto & row ) {
                return map_selection && row.position == *map_selection;
            } );
            if( selected != map_view.cells.end() ) {
                ImGui::TextWrapped( "%s", selected->name.c_str() );
                ImGui::TextWrapped( fp3d_ui::text( "%d, %d / Level %d", "%d, %d / 层 %d" ), selected->position.x(), selected->position.y(),
                                    selected->position.z() );
                if( !selected->note.empty() ) {
                    ImGui::TextWrapped( fp3d_ui::text( "Marker: %s", "标记：%s" ), selected->note.c_str() );
                }
                if( selected->route ) {
                    ImGui::TextUnformatted( fp3d_ui::text( "The travel route passes here.", "原版旅行路线经过此处" ) );
                }
                if( note_edit_position != map_selection ) {
                    note_edit_position = map_selection;
                    note_draft = selected->note;
                    note_color_choice = fp3d_map::marker_color_index( selected->note_text );
                    note_status.clear();
                    confirm_note_delete = false;
                }
                ImGui::Separator();
                ImGui::TextUnformatted( fp3d_ui::text( "Location Marker", "地点标记" ) );
                ImGui::BeginDisabled( !selected->editable );
                ImGui::InputTextMultiline( "##标记内容", &note_draft,
                                           ImVec2( -1, 90 * scale ) );
                if( ImGui::BeginCombo( fp3d_ui::text( "X Marker Color", "X 标记颜色" ), fp3d_map::marker_color_name( note_color_choice ) ) ) {
                    for( int color = 0; color < fp3d_map::marker_palette_size; ++color ) {
                        if( ImGui::Selectable( fp3d_map::marker_color_name( color ),
                                               note_color_choice == color ) ) {
                            note_color_choice = color;
                        }
                    }
                    ImGui::EndCombo();
                }
                const auto tint = fp3d_map::marker_color( fp3d_map::format_marker( "x", note_color_choice ) );
                ImGui::TextColored( ImVec4( tint.red / 255.0f, tint.green / 255.0f,
                                            tint.blue / 255.0f, 1.0f ), "X" );
                ImGui::SameLine();
                ImGui::TextUnformatted( fp3d_ui::text( "Markers appear on the map and compass.", "标记会显示在地图和罗盘上" ) );
                ImGui::BeginDisabled( note_draft.empty() );
                if( yellow_button( fp3d_ui::text( "Save Marker", "保存标记" ) ) ) {
                    pending_note = std::make_pair( selected->position,
                                                   fp3d_map::format_marker( note_draft, note_color_choice ) );
                    confirm_note_delete = false;
                }
                ImGui::EndDisabled();
                ImGui::BeginDisabled( selected->note_text.empty() );
                if( yellow_button( fp3d_ui::text( "Delete Marker", "删除标记" ) ) ) {
                    confirm_note_delete = true;
                }
                ImGui::EndDisabled();
                if( confirm_note_delete ) {
                    ImGui::TextWrapped( fp3d_ui::text( "Delete the marker at this location?", "删除此位置的标记？" ) );
                    if( yellow_button( fp3d_ui::text( "Confirm Deletion", "确认删除" ) ) ) {
                        pending_note = std::make_pair( selected->position, std::string() );
                        confirm_note_delete = false;
                    }
                    if( yellow_button( fp3d_ui::text( "Keep Marker", "保留标记" ) ) ) { confirm_note_delete = false; }
                }
                ImGui::EndDisabled();
                if( !selected->editable ) {
                    ImGui::TextWrapped( fp3d_ui::text( "This area hasn't loaded yet. Markers can't be added here.", "此区域尚未载入，暂不能添加标记。" ) );
                }
                if( !note_status.empty() ) { ImGui::TextWrapped( "%s", note_status.c_str() ); }
                ImGui::TextWrapped( fp3d_ui::text( "Save your edits before selecting a different location.", "编辑后点击保存；切换位置会放弃未保存的修改。" ) );
                ImGui::Separator();
                const bool can_travel = selected->known && selected->position.z() == you.posz() &&
                                        selected->position != map_view.player;
                ImGui::BeginDisabled( !can_travel );
                if( yellow_button( fp3d_input::vehicle_controls() ? fp3d_ui::text( "Drive Here…", "驾车前往此处…" ) : fp3d_ui::text( "Walk Here…", "步行前往此处…" ) ) ) {
                    pending_travel = selected->position;
                }
                ImGui::EndDisabled();
                ImGui::TextWrapped( fp3d_ui::text( "Choose a known tile on the same level, then confirm to start traveling.", "选择同层已知地点后，按原版确认并开始旅行。" ) );
            }
            ImGui::Separator();
            ImGui::TextUnformatted( fp3d_ui::text( "Current Destination", "当前目的地" ) );
            if( map_view.objective ) {
                const auto &p = *map_view.objective;
                ImGui::TextWrapped( fp3d_ui::text( "%d, %d / Level %d", "%d, %d / 层 %d" ), p.x(), p.y(), p.z() );
                if( yellow_button( fp3d_ui::text( "Center on Destination", "定位目的地" ) ) ) {
                    map_center = p;
                    map_selection = p;
                    map_loaded = false;
                }
            } else {
                ImGui::TextDisabled( fp3d_ui::text( "No travel destination or mission target", "无旅行终点或任务目标" ) );
            }
            bool navigation = fp3d_hud::navigation_enabled();
            if( ImGui::Checkbox( fp3d_ui::text( "Show Destination Direction", "显示目的地方向" ), &navigation ) ) {
                fp3d_hud::set_navigation_enabled( navigation );
            }
            ImGui::TextWrapped( fp3d_ui::text( "Shows explored terrain and markers. Yellow: markers; blue: route; orange outline: destination; teal outline: player.", "只展示原版已知地形与标记；黄色为标记，蓝色为路线，橙框为目的地，青框为玩家。" ) );
            compatible( ACTION_MAP, fp3d_ui::text( "Travel / Full Map (Classic)", "旅行 / 完整地图（原版）" ) );
        }
        void map_page() {
            const scoped_rng_restore preserve;
            palette::title( fp3d_ui::text( "Map", "地图" ) );
            if( overmap_icons_revision != fp3d_materials::revision() ) {
                overmap_image.reset();
                map_loaded = false;
                overmap_icons_revision = fp3d_materials::revision();
            }
            if( !map_loaded ) {
                if( !map_selection ) {
                    map_center = you.pos_abs_omt();
                    map_selection = map_center;
                }
                map_view = fp3d_map::capture( you, map_center, map_radius );
                overmap_image = overmap_tilecontext ?
                                overmap_tilecontext->overmap_texture( map_view.center, map_view.radius ) :
                                SDL_Texture_Ptr();
                map_center = map_view.center;
                map_loaded = true;
            }
            const float width = ImGui::GetContentRegionAvail().x;
            const float height = std::max( 100.0f, ImGui::GetContentRegionAvail().y - 85 * scale );
            const bool compact = width < 1100 * scale;
            const float side = width * ( compact ? .27f : .21f );
            ImGui::BeginChild( fp3d_ui::text( "Map Markers", "地图标记" ), ImVec2( side, height ), true );
            ImGui::TextUnformatted( fp3d_ui::text( "Map Range", "地图范围" ) );
            ImGui::SetNextItemWidth( -1 );
            const char *ranges[] = { fp3d_ui::text( "Nearby 17×17", "附近 17×17" ), fp3d_ui::text( "Local 25×25", "周边 25×25" ), fp3d_ui::text( "Distant 37×37", "远处 37×37" ), fp3d_ui::text( "Wide 65×65", "全景 65×65" ) };
            const int radii[] = { 8, 12, 18, 32 };
            int zoom = map_radius == 32 ? 3 : map_radius == 8 ? 0 : map_radius == 18 ? 2 : 1;
            if( ImGui::Combo( "##地图范围", &zoom, ranges, 4 ) ) {
                map_radius = radii[zoom];
                map_loaded = false;
            }
            if( yellow_button( fp3d_ui::text( "Center on Player", "回到玩家" ) ) ) {
                map_center = you.pos_abs_omt();
                map_selection = map_center;
                map_loaded = false;
            }
            const auto pan = [&]( int x, int y, int z ) {
                map_center += tripoint_rel_omt( x, y, z );
                map_selection = map_center;
                map_loaded = false;
            };
            if( yellow_small_button( fp3d_ui::text( "North", "北" ) ) ) {
                pan( 0, -map_radius, 0 );
            }
            if( yellow_small_button( fp3d_ui::text( "West", "西" ) ) ) {
                pan( -map_radius, 0, 0 );
            }
            ImGui::SameLine();
            if( yellow_small_button( fp3d_ui::text( "East", "东" ) ) ) {
                pan( map_radius, 0, 0 );
            }
            if( yellow_small_button( fp3d_ui::text( "South", "南" ) ) ) {
                pan( 0, map_radius, 0 );
            }
            if( yellow_small_button( fp3d_ui::text( "Up a Level", "上层" ) ) ) {
                pan( 0, 0, 1 );
            }
            ImGui::SameLine();
            if( yellow_small_button( fp3d_ui::text( "Down a Level", "下层" ) ) ) {
                pan( 0, 0, -1 );
            }
            ImGui::Checkbox( fp3d_ui::text( "Show Route", "显示路线" ), &show_map_route );
            ImGui::Separator();
            ImGui::TextUnformatted( fp3d_ui::text( "Markers in Range", "此范围的标记" ) );
            int notes = 0;
            for( size_t i = 0; i < map_view.cells.size(); ++i ) {
                const auto &row = map_view.cells[i];
                if( row.note.empty() ) {
                    continue;
                }
                ++notes;
                ImGui::PushID( static_cast<int>( i ) );
                if( ImGui::Selectable( "##note", map_selection && row.position == *map_selection ) ) {
                    map_selection = row.position;
                }
                const ImVec2 note_min = ImGui::GetItemRectMin();
                const ImVec2 note_max = ImGui::GetItemRectMax();
                const ImVec4 note_clip( note_min.x, note_min.y, note_max.x, note_max.y );
                const auto marker_tint = fp3d_map::marker_color( row.note_text );
                ImGui::GetWindowDrawList()->AddText( note_min,
                        IM_COL32( marker_tint.red, marker_tint.green, marker_tint.blue, 255 ), "X" );
                ImGui::GetWindowDrawList()->AddText( ImGui::GetFont(), ImGui::GetFontSize(),
                        ImVec2( note_min.x + 19 * scale, note_min.y ),
                        ImGui::GetColorU32( ImGuiCol_Text ), row.note.c_str(), nullptr, 0, &note_clip );
                if( ImGui::IsItemHovered() ) {
                    ImGui::BeginTooltip();
                    ImGui::PushTextWrapPos( 300 * scale );
                    ImGui::TextUnformatted( row.note.c_str() );
                    ImGui::PopTextWrapPos();
                    ImGui::EndTooltip();
                }
                ImGui::PopID();
            }
            if( notes == 0 ) {
                ImGui::TextDisabled( fp3d_ui::text( "No markers", "没有标记" ) );
            }
            if( compact ) {
                ImGui::Separator();
                map_details();
            }
            ImGui::EndChild();
            ImGui::SameLine();
            const float canvas_width = compact ? 0 : ImGui::GetContentRegionAvail().x - side - 8;
            ImGui::BeginChild( fp3d_ui::text( "Map View", "地图画布" ), ImVec2( canvas_width, height ), true,
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse );
            ImGui::Text( fp3d_ui::text( "North Up / Level %d", "北在上方 / 层 %d" ), map_view.center.z() );
            const auto available = ImGui::GetContentRegionAvail();
            const int diameter = map_view.radius * 2 + 1;
            const float tile = std::max( 1.0f, std::min( available.x, available.y ) / diameter );
            const float extent = tile * diameter;
            ImVec2 origin = ImGui::GetCursorScreenPos();
            origin.x += std::max( 0.0f, ( available.x - extent ) * .5f );
            ImGui::SetCursorScreenPos( origin );
            ImGui::InvisibleButton( "##map_cells", ImVec2( extent, extent ) );
            if( ImGui::IsItemActivated() ) {
                map_drag_start = ImGui::GetIO().MousePos;
                map_drag_anchor = map_center;
            }
            // Left-drag pans the overmap without moving the character or spending turns.
            if( ImGui::IsItemActive() && ImGui::IsMouseDragging( ImGuiMouseButton_Left, 4 * scale ) ) {
                const ImVec2 mouse = ImGui::GetIO().MousePos;
                const int dx = static_cast<int>( std::lround( ( mouse.x - map_drag_start.x ) / tile ) );
                const int dy = static_cast<int>( std::lround( ( mouse.y - map_drag_start.y ) / tile ) );
                const tripoint_abs_omt shifted = map_drag_anchor + tripoint_rel_omt( -dx, -dy, 0 );
                if( shifted != map_center ) {
                    map_center = shifted;
                    map_loaded = false;
                }
            }
            if( ImGui::IsItemHovered() ) {
                const auto mouse = ImGui::GetIO().MousePos;
                const int x = std::clamp( static_cast<int>( ( mouse.x - origin.x ) / tile ), 0, diameter - 1 );
                const int y = std::clamp( static_cast<int>( ( mouse.y - origin.y ) / tile ), 0, diameter - 1 );
                const auto &row = map_view.cells[y * diameter + x];
                if( ImGui::IsItemClicked( ImGuiMouseButton_Left ) ) {
                    map_selection = row.position;
                }
                if( ImGui::IsItemClicked( ImGuiMouseButton_Right ) ) {
                    map_selection = row.position;
                    map_context_position = row.position;
                    ImGui::OpenPopup( fp3d_ui::text( "Map Tile Actions", "地图单格操作" ) );
                }
                if( !ImGui::IsMouseDragging( ImGuiMouseButton_Left, 4 * scale ) ) {
                    ImGui::BeginTooltip();
                    ImGui::PushTextWrapPos( 300 * scale );
                    ImGui::TextUnformatted( row.name.c_str() );
                    ImGui::Text( fp3d_ui::text( "%d, %d / Level %d", "%d, %d / 层 %d" ), row.position.x(), row.position.y(), row.position.z() );
                    if( !row.note.empty() ) {
                        ImGui::TextWrapped( "%s", row.note.c_str() );
                    }
                    ImGui::PopTextWrapPos();
                    ImGui::EndTooltip();
                }
            }
            bool open_marker_popup = false;
            if( ImGui::BeginPopup( fp3d_ui::text( "Map Tile Actions", "地图单格操作" ) ) ) {
                if( map_context_position ) {
                    const auto found = std::find_if( map_view.cells.begin(), map_view.cells.end(),
                    [&]( const fp3d_map::cell &entry ) {
                        return entry.position == *map_context_position;
                    } );
                    if( found != map_view.cells.end() ) {
                        ImGui::Text( fp3d_ui::text( "%d, %d / Level %d", "%d, %d / 层 %d" ), found->position.x(), found->position.y(),
                                     found->position.z() );
                        ImGui::Separator();
                        const bool can_travel = found->known &&
                            found->position.z() == you.posz() &&
                            found->position != map_view.player;
                        if( ImGui::MenuItem( fp3d_ui::text( "Move Here…", "移动到此处…" ), nullptr, false, can_travel ) ) {
                            pending_travel = found->position;
                        }
                        if( ImGui::MenuItem( found->note_text.empty() ? fp3d_ui::text( "Add X Marker…", "添加 X 标记…" ) :
                                             fp3d_ui::text( "Edit X Marker…", "编辑 X 标记…" ), nullptr, false, found->editable ) ) {
                            map_selection = found->position;
                            note_edit_position = found->position;
                            note_draft = found->note;
                            note_color_choice = fp3d_map::marker_color_index( found->note_text );
                            note_status.clear();
                            open_marker_popup = true;
                        }
                    }
                }
                ImGui::EndPopup();
            }
            if( open_marker_popup ) {
                ImGui::OpenPopup( fp3d_ui::text( "Edit X Map Marker", "编辑 X 地图标记" ) );
            }
            if( ImGui::BeginPopupModal( fp3d_ui::text( "Edit X Map Marker", "编辑 X 地图标记" ), nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
                ImGui::TextUnformatted( fp3d_ui::text( "Marker Note", "标记说明" ) );
                ImGui::SetNextItemWidth( 290 * scale );
                ImGui::InputText( "##弹窗标记内容", &note_draft );
                if( ImGui::BeginCombo( fp3d_ui::text( "Marker Color", "标记颜色" ), fp3d_map::marker_color_name( note_color_choice ) ) ) {
                    for( int i = 0; i < fp3d_map::marker_palette_size; ++i ) {
                        if( ImGui::Selectable( fp3d_map::marker_color_name( i ), note_color_choice == i ) ) {
                            note_color_choice = i;
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::BeginDisabled( note_draft.empty() || !map_context_position );
                if( yellow_button( fp3d_ui::text( "Save X Marker", "保存 X 标记" ) ) && map_context_position ) {
                    pending_note = std::make_pair( *map_context_position,
                                      fp3d_map::format_marker( note_draft, note_color_choice ) );
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if( yellow_button( fp3d_ui::text( "Cancel", "取消" ) ) ) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            auto *draw = ImGui::GetWindowDrawList();
            if( overmap_image ) {
                draw->AddImage( ( ImTextureID )( intptr_t )overmap_image.get(), origin,
                                ImVec2( origin.x + extent, origin.y + extent ) );
            }
            for( size_t i = 0; i < map_view.cells.size(); ++i ) {
                const auto &row = map_view.cells[i];
                const ImVec2 start( origin.x + ( i % diameter ) * tile, origin.y + ( i / diameter ) * tile );
                const ImVec2 end( start.x + tile, start.y + tile );
                const ImVec2 middle( start.x + tile * .5f, start.y + tile * .5f );
                const auto &pair = cata_cursesport::colorpairs[row.color.to_color_pair_index()];
                const auto &rgb = windowsPalette[static_cast<int>( pair.FG ) + ( row.color.is_bold() ? 8 : 0 )];
                const ImVec4 foreground( rgb.r / 255.0f, rgb.g / 255.0f, rgb.b / 255.0f, 1 );
                if( !overmap_image ) {
                    draw->AddRectFilled( start, end, row.known ? ImGui::ColorConvertFloat4ToU32(
                                         ImVec4( foreground.x * .3f, foreground.y * .3f, foreground.z * .3f, 1 ) ) :
                                     palette::panel );
                    if( !row.symbol.empty() && tile >= ImGui::GetFontSize() * .8f &&
                        ImGui::GetFont()->FindGlyphNoFallback( static_cast<ImWchar>( UTF8_getch( row.symbol ) ) ) ) {
                        const auto size = ImGui::CalcTextSize( row.symbol.c_str() );
                        draw->AddText( ImVec2( middle.x - size.x * .5f, middle.y - size.y * .5f ),
                                       ImGui::ColorConvertFloat4ToU32( foreground ), row.symbol.c_str() );
                    }
                }
                if( show_map_route && row.route ) {
                    draw->AddRectFilled( ImVec2( middle.x - 2, middle.y - 2 ),
                                         ImVec2( middle.x + 2, middle.y + 2 ), palette::accent );
                }
                if( !row.note_text.empty() ) {
                    const auto tint = fp3d_map::marker_color( row.note_text );
                    const ImU32 color = IM_COL32( tint.red, tint.green, tint.blue, 255 );
                    const float arm = std::max( 2.0f, std::min( 10.0f * scale, tile * .31f ) );
                    // Draw high-contrast crossed strokes instead of a missing image.
                    const ImVec2 a( middle.x - arm, middle.y - arm );
                    const ImVec2 b( middle.x + arm, middle.y + arm );
                    const ImVec2 c( middle.x - arm, middle.y + arm );
                    const ImVec2 d( middle.x + arm, middle.y - arm );
                    draw->AddLine( a, b, palette::background, 4.0f * scale );
                    draw->AddLine( c, d, palette::background, 4.0f * scale );
                    draw->AddLine( a, b, color, 2.4f * scale );
                    draw->AddLine( c, d, color, 2.4f * scale );
                }
                if( row.objective || row.position == map_view.player ||
                    ( map_selection && row.position == *map_selection ) ) {
                    draw->AddRect( start, end, row.objective ? palette::warning :
                                   row.position == map_view.player ? palette::accent :
                                   palette::text, 0, 0, 2 );
                }
            }
            draw->PushClipRect( origin, ImVec2( origin.x + extent, origin.y + extent ), true );
            for( const auto &city : map_view.cities ) {
                const auto size = ImGui::CalcTextSize( city.name.c_str() );
                const ImVec2 pos( origin.x + ( city.position.x() - map_view.center.x() +
                                              map_view.radius + .5f ) * tile - size.x * .5f,
                                  origin.y + ( city.position.y() - map_view.center.y() +
                                              map_view.radius + .5f ) * tile - size.y * .5f );
                draw->AddRectFilled( pos, ImVec2( pos.x + size.x, pos.y + size.y ),
                                     surface_color( palette::background ) );
                draw->AddText( pos, palette::heading, city.name.c_str() );
            }
            draw->PopClipRect();
            ImGui::EndChild();
            if( !compact ) {
                ImGui::SameLine();
                ImGui::BeginChild( fp3d_ui::text( "Map Objectives", "地图目标" ), ImVec2( 0, height ), true );
                map_details();
                ImGui::EndChild();
            }
        }
        void construction() {
            palette::title( fp3d_ui::text( "Construction", "建造" ) );
            if( !projects_loaded ) {
                const auto previous = selected_project < projects.size() ? projects[selected_project].id :
                                      construction_group_str_id();
                projects = fp3d_construction::catalogue();
                const auto found = std::find_if( projects.begin(), projects.end(), [&]( const auto &entry ) {
                    return entry.id == previous;
                } );
                selected_project = found != projects.end() ? static_cast<size_t>( found - projects.begin() ) : 0;
                project_details = projects.empty() ? std::string() :
                                  fp3d_construction::details( projects[selected_project].id, &you );
                projects_loaded = true;
            }
            const float height = std::max( 100.0f, ImGui::GetContentRegionAvail().y - 85 * scale );
            const float width = ImGui::GetContentRegionAvail().x;
            const bool category_sidebar = width >= 1100 * scale;
            const float category_width = category_sidebar ? std::clamp( width * .16f, 130 * scale,
                                         190 * scale ) : 0;
            const float remaining = width - ( category_sidebar ? category_width +
                                             ImGui::GetStyle().ItemSpacing.x : 0 );
            const auto category_options = [&]() {
                if( ImGui::Selectable( fp3d_ui::text( "All", "全部" ), project_category.empty() ) ) {
                    project_category.clear();
                }
                std::set<std::string> categories;
                for( const auto &entry : projects ) {
                    categories.insert( entry.category );
                }
                for( const auto &category : categories ) {
                    if( ImGui::Selectable( category.c_str(), project_category == category ) ) {
                        project_category = category;
                    }
                    if( ImGui::IsItemHovered() ) {
                        ImGui::SetTooltip( "%s", category.c_str() );
                    }
                }
            };
            if( category_sidebar ) {
                ImGui::BeginChild( fp3d_ui::text( "Construction Categories", "建造分类" ), ImVec2( category_width, height ), true );
                ImGui::TextUnformatted( fp3d_ui::text( "Construction Categories", "建造分类" ) );
                ImGui::Separator();
                category_options();
                ImGui::EndChild();
                ImGui::SameLine();
            }
            ImGui::BeginChild( fp3d_ui::text( "Construction Projects", "建造项目" ), ImVec2( remaining * .46f, height ), true );
            ImGui::SetNextItemWidth( -1 );
            ImGui::InputTextWithHint( "##建造搜索", fp3d_ui::text( "Search construction projects", "搜索建造项目" ), &project_search );
            if( !category_sidebar ) {
                ImGui::SetNextItemWidth( -1 );
                if( ImGui::BeginCombo( "##建造分类",
                                      project_category.empty() ? fp3d_ui::text( "All", "全部" ) : project_category.c_str() ) ) {
                    category_options();
                    ImGui::EndCombo();
                }
                if( ImGui::IsItemHovered() ) {
                    ImGui::SetTooltip( fp3d_ui::text( "Construction Categories", "建造分类" ) );
                }
            }
            bool selected_visible = false;
            std::optional<size_t> first;
            for( size_t i = 0; i < projects.size(); ++i ) {
                const auto &entry = projects[i];
                if( !lcmatch( entry.name, project_search ) ||
                    ( !project_category.empty() && entry.category != project_category ) ) {
                    continue;
                }
                if( !first ) {
                    first = i;
                }
                ImGui::PushID( static_cast<int>( i ) );
                if( ImGui::Selectable( entry.name.c_str(), selected_project == i ) ) {
                    selected_project = i;
                    project_details = fp3d_construction::details( entry.id, &you );
                }
                selected_visible = selected_visible || selected_project == i;
                if( ImGui::IsItemHovered() ) {
                    ImGui::SetTooltip( "%s", entry.name.c_str() );
                }
                ImGui::PopID();
            }
            if( !selected_visible && first ) {
                selected_project = *first;
                project_details = fp3d_construction::details( projects[*first].id, &you );
            }
            if( !first ) {
                ImGui::TextUnformatted( fp3d_ui::text( "No matching construction projects.", "没有匹配的建造项目。" ) );
            }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild( fp3d_ui::text( "Construction Details", "建造说明" ), ImVec2( 0, height ), true );
            if( first ) {
                const auto &entry = projects[selected_project];
                ImGui::TextWrapped( "%s / %s", entry.name.c_str(), entry.category.c_str() );
                ImGui::TextWrapped( fp3d_ui::text( "Uses the base game's location, material, skill, lighting, and faction checks.", "位置、材料、技能、光照及所属势力沿用原版检查。" ) );
                if( yellow_button( fp3d_ui::text( "Choose a Location and Preview", "选择位置并预览" ) ) ) {
                    fp3d_inventory::operation request;
                    request.kind = fp3d_inventory::operation_kind::native;
                    request.native_action = ACTION_CONSTRUCT;
                    request.construction_group = entry.id;
                    result = std::move( request );
                    is_open = false;
                }
                ImGui::Separator();
                cataimgui::draw_colored_text( project_details, ImGui::GetContentRegionAvail().x );
            }
            ImGui::EndChild();
            compatible( ACTION_CONSTRUCT, fp3d_ui::text( "Full Construction Menu (Classic)", "完整建造菜单（原版兼容）" ) );
        }
        void journal_page( bool people ) {
            palette::title( people ? fp3d_ui::text( "Companions", "队友" ) : fp3d_ui::text( "Missions", "任务" ) );
            if( !journal_loaded ) {
                journal = fp3d_journal::capture( you, get_map() );
                journal_loaded = true;
            }
            const float height = ImGui::GetContentRegionAvail().y - 85 * scale;
            if( people ) {
                const float width = ImGui::GetContentRegionAvail().x;
                const bool compact = width < 1250 * scale;
                ImGui::BeginChild( fp3d_ui::text( "Visible Characters", "可见人物" ), ImVec2( width * .29f, height ), true );
                ImGui::SetNextItemWidth( -1 );
                ImGui::InputTextWithHint( "##人物搜索", fp3d_ui::text( "Search visible characters", "搜索可见人物" ), &people_search );
                if( yellow_button( fp3d_ui::text( "Refresh Character List", "刷新人物列表" ) ) ) { journal_loaded = false; }
                std::vector<const fp3d_journal::person_entry *> filtered;
                const fp3d_journal::person_entry *person = nullptr;
                for( const auto &entry : journal.people ) {
                    if( !lcmatch( entry.name, people_search ) ) {
                        continue;
                    }
                    filtered.push_back( &entry );
                    if( entry.id == selected_person ) {
                        person = &entry;
                    }
                }
                if( !person && !filtered.empty() ) {
                    person = filtered.front();
                    selected_person = person->id;
                }
                for( const auto *entry : filtered ) {
                    ImGui::PushID( entry->id );
                    if( ImGui::Selectable( entry->name.c_str(), selected_person == entry->id ) ) {
                        selected_person = entry->id;
                        person = entry;
                    }
                    if( ImGui::IsItemHovered() ) {
                        ImGui::SetTooltip( "%s", entry->name.c_str() );
                    }
                    ImGui::TextDisabled( fp3d_ui::text( "%d tiles / %s", "%d 格 / %s" ), entry->distance,
                                         entry->following ? fp3d_ui::text( "Following", "正在跟随" ) : entry->ally ? fp3d_ui::text( "Companions", "队友" ) : fp3d_ui::text( "Not in Party", "尚未入队" ) );
                    ImGui::PopID();
                }
                if( filtered.empty() ) {
                    ImGui::TextWrapped( fp3d_ui::text( "No matching visible characters on this level.", "没有匹配的当前同层可见人物。" ) );
                }
                ImGui::EndChild();
                const auto actions = [&]() {
                    ImGui::TextUnformatted( fp3d_ui::text( "Character Actions", "人物操作" ) );
                    if( !person ) {
                        ImGui::TextDisabled( fp3d_ui::text( "Select a character on the left.", "先从左侧选择人物" ) );
                        return;
                    }
                    ImGui::BeginDisabled( person->distance > 1 );
                    if( yellow_button( fp3d_ui::text( "Talk to This Character…", "与此人物交谈…" ) ) ) {
                        if( fp3d_journal::dialogue_target( you, here, person->id, person->position ) ) {
                            fp3d_inventory::operation request;
                            request.kind = fp3d_inventory::operation_kind::native;
                            request.native_action = ACTION_CHAT;
                            request.talking_npc_id = person->id;
                            request.destination_tile = person->position;
                            result = std::move( request );
                            is_open = false;
                        } else {
                            action_message = fp3d_ui::text( "This character moved or can't talk right now. Refresh the Companions tab.", "此人物已移动或当前无法交谈，请刷新队友页。" );
                            journal_loaded = false;
                        }
                    }
                    ImGui::EndDisabled();
                    if( person->distance > 1 ) {
                        ImGui::TextWrapped( fp3d_ui::text( "Move to an adjacent tile to talk.", "靠近到相邻一格后可交谈。" ) );
                    }
                    for( const auto order : {
                             npc_orders::kind::guard, npc_orders::kind::follow
                         } ) {
                        ImGui::BeginDisabled( order == npc_orders::kind::guard ? !person->can_guard : !person->can_follow );
                        if( yellow_button( order == npc_orders::kind::guard ? fp3d_ui::text( "Guard Here", "原地守卫" ) : fp3d_ui::text( "Resume Following", "继续跟随" ) ) ) {
                            fp3d_inventory::operation request;
                            request.kind = fp3d_inventory::operation_kind::follower_order;
                            request.talking_npc_id = person->id;
                            request.destination_tile = person->position;
                            request.follower_command = order;
                            result = std::move( request );
                        }
                        ImGui::EndDisabled();
                    }
                    ImGui::TextWrapped( fp3d_ui::text( "Guard and follow commands use the base game's hearing, shouting, and action costs. Trade and recruitment are confirmed through dialogue.", "守卫/跟随沿用原版听力、喊话与行动消耗。交易和招募仍由原版对话确认。" ) );
                };
                ImGui::SameLine();
                ImGui::BeginChild( fp3d_ui::text( "Character Details", "人物详情" ), ImVec2( compact ? 0 : width * .43f, height ), true );
                if( person ) {
                    ImGui::TextWrapped( "%s", person->name.c_str() );
                    ImGui::Separator();
                    ImGui::TextWrapped( fp3d_ui::text( "Attitude: %s", "态度：%s" ), person->attitude.c_str() );
                    ImGui::TextWrapped( fp3d_ui::text( "Distance: %d tiles / Level: %d", "距离：%d 格 / 楼层：%d" ), person->distance, person->position.z() );
                    ImGui::TextWrapped( fp3d_ui::text( "Relationship: %s", "关系：%s" ), person->ally ? fp3d_ui::text( "Companions", "队友" ) : fp3d_ui::text( "Not in Party", "尚未入队" ) );
                    ImGui::TextWrapped( fp3d_ui::text( "Follow Status: %s", "跟随状态：%s" ), person->following ? fp3d_ui::text( "Following", "正在跟随" ) : fp3d_ui::text( "Not Following", "当前没有跟随" ) );
                } else {
                    ImGui::TextWrapped( fp3d_ui::text( "Only characters visible on the same level appear here.", "这里只列出角色当前可以看见的同层人物。" ) );
                }
                if( compact ) {
                    ImGui::Separator();
                    actions();
                }
                ImGui::EndChild();
                if( !compact ) {
                    ImGui::SameLine();
                    ImGui::BeginChild( fp3d_ui::text( "Companion Actions", "队友操作" ), ImVec2( 0, height ), true );
                    actions();
                    ImGui::EndChild();
                }
                compatible( ACTION_CHAT, fp3d_ui::text( "Dialogue and Companion Commands (Classic)", "对话与队友指令（原版确认）" ) );
                return;
            }
            const float width = ImGui::GetContentRegionAvail().x;
            const bool compact = width < 1250 * scale;
            ImGui::BeginChild( fp3d_ui::text( "Mission List", "任务列表" ), ImVec2( width * .29f, height ), true );
            ImGui::TextUnformatted( fp3d_ui::text( "Mission Status", "任务状态" ) );
            ImGui::SetNextItemWidth( -1 );
            ImGui::Combo( "##任务状态", &mission_state, fp3d_ui::text( "Active\0Completed\0Failed\0", "进行中\0已完成\0失败\0" ) );
            ImGui::SetNextItemWidth( -1 );
            ImGui::InputTextWithHint( "##任务搜索", fp3d_ui::text( "Search missions", "搜索任务" ), &mission_search );
            if( yellow_button( fp3d_ui::text( "Refresh Mission List", "刷新任务列表" ) ) ) { journal_loaded = false; }
            std::vector<const fp3d_journal::mission_entry *> filtered;
            const fp3d_journal::mission_entry *mission = nullptr;
            for( const auto &entry : journal.missions ) {
                if( entry.state != mission_state || !lcmatch( entry.name, mission_search ) ) {
                    continue;
                }
                filtered.push_back( &entry );
                if( entry.id == selected_mission ) {
                    mission = &entry;
                }
            }
            if( !mission && !filtered.empty() ) {
                mission = filtered.front();
                selected_mission = mission->id;
            }
            for( const auto *entry : filtered ) {
                ImGui::PushID( entry->id );
                if( ImGui::Selectable( ( ( entry->tracked ? fp3d_ui::text( "[Tracked] ", "[追踪] " ) : "" ) + entry->name ).c_str(),
                                       selected_mission == entry->id ) ) {
                    selected_mission = entry->id;
                    mission = entry;
                }
                if( ImGui::IsItemHovered() ) {
                    ImGui::SetTooltip( "%s", entry->name.c_str() );
                }
                ImGui::PopID();
            }
            if( filtered.empty() ) {
                ImGui::TextUnformatted( fp3d_ui::text( "No matching missions.", "没有匹配的任务。" ) );
            }
            ImGui::EndChild();
            const auto actions = [&]() {
                palette::title( fp3d_ui::text( "Mission Actions", "任务操作" ) );
                if( !mission ) {
                    ImGui::TextWrapped( fp3d_ui::text( "Select a mission on the left.", "先从左侧选择任务。" ) );
                    return;
                }
                if( mission->tracked ) {
                    ImGui::TextWrapped( fp3d_ui::text( "This mission is tracked.", "正在追踪此任务。" ) );
                } else if( mission->state != 0 ) {
                    ImGui::TextWrapped( fp3d_ui::text( "Only active missions can be tracked.", "仅进行中的任务可以设为追踪目标。" ) );
                } else if( yellow_button( fp3d_ui::text( "Track This Mission", "追踪此任务" ) ) ) {
                    fp3d_inventory::operation request;
                    request.kind = fp3d_inventory::operation_kind::native;
                    request.native_action = ACTION_MISSIONS;
                    request.tracking_mission = mission->id;
                    result = std::move( request );
                    is_open = false;
                }
            };
            ImGui::SameLine();
            ImGui::BeginChild( fp3d_ui::text( "Mission Details", "任务详情" ), ImVec2( compact ? 0 : width * .43f, height ), true );
            if( mission ) {
                ImGui::TextWrapped( "%s", mission->name.c_str() );
                ImGui::TextWrapped( "%s", mission->destination.c_str() );
                if( !mission->deadline.empty() ) {
                    ImGui::TextWrapped( "%s", mission->deadline.c_str() );
                }
                ImGui::Separator();
                ImGui::TextWrapped( "%s", mission->description.c_str() );
            } else {
                ImGui::TextWrapped( fp3d_ui::text( "Select a mission to see its objectives, deadline, and description.", "从左侧选择任务后查看目标、期限与说明。" ) );
            }
            if( compact ) {
                ImGui::Separator();
                actions();
            }
            ImGui::EndChild();
            if( !compact ) {
                ImGui::SameLine();
                ImGui::BeginChild( fp3d_ui::text( "Mission Actions", "任务操作" ), ImVec2( 0, height ), true );
                actions();
                ImGui::EndChild();
            }
            compatible( ACTION_MISSIONS, fp3d_ui::text( "Full Mission Manager (Classic)", "完整任务管理（原版兼容）" ) );
        }
        void crafting() {
            palette::title( fp3d_ui::text( "Crafting", "制作" ) );
            if( crafting_position ) {
                ImGui::TextWrapped( fp3d_ui::text( "Quick Crafting · %s", "简易制作 · %s" ), here.name( here.get_bub( *crafting_position ) ).c_str() );
            }
            if( !recipes_loaded ) {
                const recipe_id previous = selected_recipe < recipes.size() ? recipes[selected_recipe].id : recipe_id();
                recipes = fp3d_crafting::capture( you );
                const auto found = std::find_if( recipes.begin(), recipes.end(), [&]( const auto &entry ) {
                    return entry.id == previous;
                } );
                selected_recipe = found != recipes.end() ? static_cast<size_t>( found - recipes.begin() ) : 0;
                recipe_details = recipes.empty() ? std::string() :
                                 fp3d_crafting::details( recipes[selected_recipe].id, you, crafting_batch );
                recipes_loaded = true;
            }
            const float height = std::max( 100.0f, ImGui::GetContentRegionAvail().y - 85 * scale );
            const float width = ImGui::GetContentRegionAvail().x;
            const bool category_sidebar = width >= 1100 * scale;
            const float category_width = category_sidebar ? std::clamp( width * .16f, 130 * scale,
                                         190 * scale ) : 0;
            const float remaining = width - ( category_sidebar ? category_width +
                                             ImGui::GetStyle().ItemSpacing.x : 0 );
            std::map<crafting_category_id, std::string> categories;
            for( const auto &entry : recipes ) {
                categories.emplace( entry.category, entry.category_name );
            }
            const auto category_options = [&]() {
                if( ImGui::Selectable( fp3d_ui::text( "All", "全部" ), !recipe_category ) ) {
                    recipe_category.reset();
                }
                for( const auto &[id, name] : categories ) {
                    ImGui::PushID( id.str().c_str() );
                    if( ImGui::Selectable( name.c_str(), recipe_category && *recipe_category == id ) ) {
                        recipe_category = id;
                    }
                    if( ImGui::IsItemHovered() ) {
                        ImGui::SetTooltip( "%s", name.c_str() );
                    }
                    ImGui::PopID();
                }
            };
            if( category_sidebar ) {
                ImGui::BeginChild( fp3d_ui::text( "Recipe Categories", "配方分类" ), ImVec2( category_width, height ), true );
                ImGui::TextUnformatted( fp3d_ui::text( "Recipe Categories", "配方分类" ) );
                ImGui::Separator();
                category_options();
                ImGui::EndChild();
                ImGui::SameLine();
            }
            ImGui::BeginChild( fp3d_ui::text( "Recipes", "配方" ), ImVec2( remaining * .53f, height ), true );
            if( !category_sidebar ) {
                const auto category = recipe_category ? categories.find( *recipe_category ) : categories.end();
                const char *name = !recipe_category ? fp3d_ui::text( "All", "全部" ) :
                                   category != categories.end() ? category->second.c_str() : fp3d_ui::text( "No matching categories", "无匹配分类" );
                ImGui::SetNextItemWidth( -1 );
                if( ImGui::BeginCombo( "##配方分类", name ) ) {
                    category_options();
                    ImGui::EndCombo();
                }
                if( ImGui::IsItemHovered() ) {
                    ImGui::SetTooltip( fp3d_ui::text( "Recipe Categories", "配方分类" ) );
                }
            }
            ImGui::TextWrapped( fp3d_ui::text( "Recipes available from memory, books, and companions: %zu", "已知、书籍与队友可用配方：%zu" ), recipes.size() );
            ImGui::SetNextItemWidth( -1 );
            ImGui::InputTextWithHint( "##配方搜索", fp3d_ui::text( "Search recipes", "搜索配方" ), &recipe_search );
            ImGui::Checkbox( fp3d_ui::text( "Favorites Only", "仅显示收藏" ), &favorite_recipes_only );
            if( ImGui::BeginCombo( fp3d_ui::text( "Primary Skill", "主技能" ), recipe_skill.empty() ? fp3d_ui::text( "All", "全部" ) : recipe_skill.c_str() ) ) {
                if( ImGui::Selectable( fp3d_ui::text( "All", "全部" ), recipe_skill.empty() ) ) {
                    recipe_skill.clear();
                }
                std::set<std::string> choices;
                for( const auto &row : recipes ) {
                    choices.insert( row.skill );
                }
                for( const auto &choice : choices ) {
                    if( ImGui::Selectable( choice.c_str(), recipe_skill == choice ) ) {
                        recipe_skill = choice;
                    }
                }
                ImGui::EndCombo();
            }
            std::vector<size_t> filtered;
            for( size_t i = 0; i < recipes.size(); ++i ) {
                if( lcmatch( recipes[i].name, recipe_search ) &&
                    ( recipe_skill.empty() || recipes[i].skill == recipe_skill ) &&
                    ( !favorite_recipes_only || fp3d_crafting::is_favorite( recipes[i].id ) ) &&
                    ( !recipe_category || recipes[i].category == *recipe_category ) ) {
                    filtered.push_back( i );
                }
            }
            if( !filtered.empty() && std::find( filtered.begin(), filtered.end(), selected_recipe ) == filtered.end() ) {
                selected_recipe = filtered.front();
                recipe_details = fp3d_crafting::details( recipes[selected_recipe].id, you, crafting_batch );
            }
            if( filtered.empty() ) {
                ImGui::TextWrapped( fp3d_ui::text( "No matching recipes. Try changing your category, search, skill, or favorites filter.", "没有匹配的配方，请修改分类、搜索、主技能或收藏筛选。" ) );
            }
            const float area = ImGui::GetContentRegionAvail().x;
            const int columns = std::max( 1, static_cast<int>( area / ( 175 * scale ) ) );
            const float cell = ( area - ( columns - 1 ) * ImGui::GetStyle().ItemSpacing.x ) / columns;
            const float card_height = 100 * scale;
            ImGuiListClipper clipper;
            clipper.Begin( ( filtered.size() + columns - 1 ) / columns,
                           card_height + ImGui::GetStyle().ItemSpacing.y );
            while( clipper.Step() ) {
                for( int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row ) {
                    for( int column = 0; column < columns; ++column ) {
                        const size_t offset = row * columns + column;
                        if( offset >= filtered.size() ) {
                            break;
                        }
                        if( column ) {
                            ImGui::SameLine();
                        }
                        const size_t index = filtered[offset];
                        const auto &entry = recipes[index];
                        ImGui::PushID( static_cast<int>( index ) );
                        if( ImGui::Selectable( "##配方", selected_recipe == index, 0, ImVec2( cell, card_height ) ) ) {
                            selected_recipe = index;
                            recipe_details = fp3d_crafting::details( entry.id, you, crafting_batch );
                        }
                        const auto start = ImGui::GetItemRectMin();
                        const auto end = ImGui::GetItemRectMax();
                        auto *draw = ImGui::GetWindowDrawList();
                        draw->PushClipRect( start, end, true );
                        const std::string key = "recipe:" + entry.id.str();
                        if( !entry.result.is_null() && !icons.count( key ) ) {
                            fp3d_snapshot::sprite sprite;
                            sprite.kind = fp3d_snapshot::sprite_kind::held_item;
                            sprite.id = entry.result.str();
                            sprite.variant = entry.variant;
                            icons.emplace( key, fp3d_materials::item_icon( sprite ) );
                        }
                        const auto icon = icons.find( key );
                        if( icon != icons.end() && icon->second ) {
                            draw->AddImage( ( ImTextureID )( intptr_t )icon->second.get(),
                                            ImVec2( start.x + 4 * scale, start.y + 4 * scale ),
                                            ImVec2( start.x + 52 * scale, start.y + 52 * scale ) );
                        }
                        const std::string name = ( fp3d_crafting::is_favorite( entry.id ) ? "★ " : "" ) + entry.name;
                        draw->AddText( nullptr, ImGui::GetFontSize(), ImVec2( start.x + 58 * scale, start.y + 4 * scale ),
                                       palette::text, name.c_str(), nullptr, cell - 64 * scale );
                        draw->PopClipRect();
                        if( ImGui::IsItemHovered() ) {
                            ImGui::SetTooltip( "%s", entry.name.c_str() );
                        }
                        ImGui::PopID();
                    }
                }
            }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild( fp3d_ui::text( "Recipe Details", "配方详情" ), ImVec2( 0, height ), true );
            if( !filtered.empty() ) {
                const auto &entry = recipes[selected_recipe];
                ImGui::TextWrapped( "%s", entry.name.c_str() );
                const bool favorite = fp3d_crafting::is_favorite( entry.id );
                if( yellow_button( favorite ? fp3d_ui::text( "Remove from Favorites", "取消配方收藏" ) : fp3d_ui::text( "Add Recipe to Favorites", "收藏配方" ) ) ) {
                    pending_recipe_favorite = std::pair{ entry.id, !favorite };
                }
                ImGui::TextWrapped( fp3d_ui::text( "Primary skill: %s / Difficulty %d", "主技能：%s / 难度 %d" ), entry.skill.c_str(), entry.difficulty );
                ImGui::TextWrapped( fp3d_ui::text( "Crafted by the player. Uses the base game's material, tool, skill, container, lighting, and morale checks.", "由玩家制作；材料、工具、技能、容器、光照和士气按原版检查。" ) );
                ImGui::SetNextItemWidth( 100 * scale );
                if( ImGui::InputInt( fp3d_ui::text( "Batch Size (1–50)", "批量（1-50）" ), &crafting_batch ) ) {
                    crafting_batch = std::clamp( crafting_batch, 1, 50 );
                    recipe_details = fp3d_crafting::details( entry.id, you, crafting_batch );
                }
                if( yellow_button( fp3d_ui::text( "Craft Selected Batch", "制作所选批量" ) ) ) {
                    fp3d_inventory::operation request;
                    request.kind = fp3d_inventory::operation_kind::craft;
                    request.crafting_recipe = entry.id;
                    request.crafting_batch = crafting_batch;
                    request.crafting_position = crafting_position;
                    result = std::move( request );
                }
                if( !crafting_position ) {
                    ImGui::TextWrapped( fp3d_ui::text( "The classic menu handles substitutions and extra confirmations. Use it below to choose another crafter.", "材料替代与特殊确认仍由原版处理；选择其他制作人请用下方完整菜单。" ) );
                    if( yellow_button( fp3d_ui::text( "Confirm Crafting in Classic Menu", "在原版确认制作" ) ) ) {
                        fp3d_inventory::operation request;
                        request.kind = fp3d_inventory::operation_kind::native;
                        request.native_action = ACTION_CRAFT;
                        request.crafting_recipe = entry.id;
                        result = std::move( request );
                        is_open = false;
                    }
                }
                ImGui::Separator();
                cataimgui::draw_colored_text( recipe_details, ImGui::GetContentRegionAvail().x );
            } else {
                ImGui::TextWrapped( recipes.empty() ? fp3d_ui::text( "No recipes available.", "当前没有可用配方。" ) : fp3d_ui::text( "No matching recipes.", "没有匹配的配方。" ) );
            }
            ImGui::EndChild();
            if( !crafting_position ) {
                compatible( ACTION_CRAFT, fp3d_ui::text( "Full Crafting Menu (Classic)", "完整制作菜单（原版兼容）" ) );
            }
        }
        void portrait() {
            const unsigned revision = fp3d_materials::revision();
            if( !portrait_checked || revision != portrait_revision ) {
                const scoped_rng_restore preserve;
                character_portrait = fp3d_materials::character_icon( you );
                portrait_revision = revision;
                portrait_checked = true;
            }
            const float side = std::max( 1.f, std::min( 172.f * scale, ImGui::GetContentRegionAvail().x ) );
            const float inset = ( ImGui::GetContentRegionAvail().x - side ) / 2;
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + inset );
            if( character_portrait ) {
                ImGui::Image( reinterpret_cast<ImTextureID>( character_portrait.get() ), ImVec2( side, side ) );
                return;
            }
            using namespace fp3d_body_figure;
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const float factor = side / height;
            for( const auto &region : regions ) {
                std::vector<ImVec2> shape;
                for( const point &p : region.outline ) {
                    shape.emplace_back( origin.x + ( side - width * factor ) / 2 + p.x * factor,
                                        origin.y + p.y * factor );
                }
                ImGui::GetWindowDrawList()->AddConcavePolyFilled( shape.data(), shape.size(), palette::container );
                ImGui::GetWindowDrawList()->AddPolyline( shape.data(), shape.size(), palette::accent,
                                                        ImDrawFlags_Closed, 1.f );
            }
            ImGui::Dummy( ImVec2( side, side ) );
        }

        void character_profile() {
            palette::title( fp3d_ui::text( "Character Profile", "人物档案" ) );
            portrait();
            palette::title( you.get_name().c_str() );
            if( const profession *job = you.get_profession() ) {
                ImGui::TextWrapped( "%s", job->gender_appropriate_name( you.male ).c_str() );
            }
            const double carried = units::to_gram( you.weight_carried() ) / 1000.0;
            const double capacity = units::to_gram( you.weight_capacity() ) / 1000.0;
            ImGui::TextWrapped( fp3d_ui::text( "Carry Weight %.1f / %.1f kg", "负重 %.1f / %.1f kg" ), carried, capacity );
            const auto load = palette::carried_weight( carried, capacity );
            ratio_bar( load.fill, load.tint );
            ImGui::TextWrapped( fp3d_ui::text( "Stamina %d / %d", "耐力 %d / %d" ), you.get_stamina(), you.get_stamina_max() );
            if( you.get_stamina_max() > 0 ) {
                const float ratio = static_cast<float>( you.get_stamina() ) / you.get_stamina_max();
                ratio_bar( ratio, health_tint( ratio ) );
            }
            for( const auto &need : needs ) {
                ImGui::TextWrapped( "%s：%s", need.first.c_str(), need.second.c_str() );
            }

            palette::title( fp3d_ui::text( "Status Effects", "状态效果" ) );
            if( effects.empty() ) {
                ImGui::TextDisabled( fp3d_ui::text( "No status effects", "暂无状态效果" ) );
            }
            for( size_t i = 0; i < effects.size(); ++i ) {
                ImGui::PushID( static_cast<int>( i ) );
                if( ImGui::TreeNode( "##effect", "%s", effects[i].first.c_str() ) ) {
                    ImGui::TextWrapped( "%s", effects[i].second.c_str() );
                    ImGui::TreePop();
                }
                ImGui::PopID();
            }
            if( ImGui::CollapsingHeader( fp3d_ui::text( "Skills", "技能" ) ) ) {
                ImGui::SetNextItemWidth( -1 );
                ImGui::InputTextWithHint( "##技能搜索", fp3d_ui::text( "Search skills", "搜索技能" ), &skill_search );
                for( const auto &row : skills ) {
                    if( lcmatch( row.name, skill_search ) ) {
                        ImGui::TextWrapped( "%s  %d / %d", row.name.c_str(), row.practical, row.theory );
                        ImGui::SetItemTooltip( "%s", row.description.c_str() );
                        ratio_bar( row.exercise / 100.f, palette::accent );
                    }
                }
            }
        }

        void body_summary( const bodypart_id &part ) const {
            const int hp = you.get_part_hp_cur( part );
            const int maximum = you.get_part_hp_max( part );
            if( maximum > 0 ) {
                ImGui::TextWrapped( fp3d_ui::text( "HP %d / %d · Encumbrance %d", "HP %d / %d · 累赘 %d" ), hp, maximum, you.encumb( part ) );
                const float ratio = static_cast<float>( hp ) / maximum;
                ratio_bar( ratio, health_tint( ratio ) );
            } else {
                ImGui::TextWrapped( fp3d_ui::text( "Encumbrance %d", "累赘 %d" ), you.encumb( part ) );
            }
        }

        void body_page( bool details ) {
            const auto parts = you.get_all_body_parts();
            if( parts.empty() ) {
                ImGui::TextDisabled( fp3d_ui::text( "No body parts to show", "暂无身体部位" ) );
                return;
            }
            if( std::find( parts.begin(), parts.end(), inspected_part ) == parts.end() ) {
                inspected_part = parts.front();
            }
            if( details ) {
                palette::title( body_part_name( inspected_part ).c_str() );
                body_summary( inspected_part );
                bool has_effect = false;
                for( const auto &reference : you.get_effects() ) {
                    const effect &status = reference.get();
                    if( status.get_bp() == inspected_part && !status.disp_name().empty() ) {
                        has_effect = true;
                        ImGui::TextWrapped( "%s", remove_color_tags( status.disp_name() ).c_str() );
                        ImGui::TextWrapped( "%s", remove_color_tags( status.disp_desc() ).c_str() );
                    }
                }
                if( !has_effect ) {
                    ImGui::TextWrapped( fp3d_ui::text( "No status effects specific to this body part", "此部位暂无专属状态效果" ) );
                }
                compatible( ACTION_USE, fp3d_ui::text( "Use Medication…", "使用药品…" ) );
                return;
            }
            const auto status_effects = you.get_effects();
            for( const bodypart_id &part : parts ) {
                ImGui::PushID( part.id().str().c_str() );
                if( detail_row( body_part_name( part ).c_str(), part == inspected_part ) ) {
                    inspected_part = part;
                }
                body_summary( part );
                for( const auto &status : status_effects ) {
                    if( status.get().get_bp() == part && !status.get().disp_name().empty() ) {
                        ImGui::TextWrapped( "%s", remove_color_tags( status.get().disp_name() ).c_str() );
                    }
                }
                ImGui::Spacing();
                ImGui::PopID();
            }
        }

        void character_gear( bool details ) {
            if( !details ) {
                coverage_filter();
                compatible( ACTION_WEAR, fp3d_ui::text( "Wear an Item…", "穿戴物品…" ) );
            }
            const auto matches = [&]( const fp3d_inventory::entry &entry ) {
                return entry.equipped && entry.location && ( gear_part.empty() ||
                       entry.location->covers( bodypart_str_id( gear_part ).id() ) );
            };
            const auto found = std::find_if( view.entries.begin(), view.entries.end(), [&]( const auto &entry ) {
                return matches( entry ) && entry.location == inspected_gear;
            } );
            if( details ) {
                if( found == view.entries.end() ) {
                    ImGui::TextWrapped( fp3d_ui::text( "Select equipment to see its details.", "选择一件装备查看详情" ) );
                    return;
                }
                const item &object = *found->location;
                if( SDL_Texture *icon = inventory_icon( object ) ) {
                    ImGui::Image( reinterpret_cast<ImTextureID>( icon ), ImVec2( 72 * scale, 72 * scale ) );
                }
                cataimgui::draw_colored_text( equipment_name( object ) + " " + object.damage_indicator() +
                                             object.degradation_symbol(), c_light_gray,
                                             ImGui::GetContentRegionAvail().x );
                ImGui::TextWrapped( fp3d_ui::text( "Weight %.2f kg · Volume %.2f L", "重量 %.2f kg · 体积 %.2f L" ), found->weight_kg, found->volume_l );
                if( you.is_worn( object ) ) {
                    palette::title( fp3d_ui::text( "Coverage and Encumbrance", "覆盖部位与累赘" ) );
                    for( const auto &part : you.get_all_body_parts() ) {
                        if( object.covers( part ) ) {
                            ImGui::TextWrapped( "%s · %d", body_part_name( part ).c_str(),
                                                object.get_encumber( you, part ) );
                        }
                    }
                    if( yellow_button( fp3d_ui::text( "Remove", "卸下" ) ) ) {
                        selected.clear();
                        submit( fp3d_inventory::operation_kind::takeoff,
                                std::distance( view.entries.begin(), found ), {}, 1 );
                    }
                }
                return;
            }
            bool any = false;
            for( const auto &entry : view.entries ) {
                if( matches( entry ) ) {
                    any = true;
                    ImGui::PushID( static_cast<const void *>( &*entry.location ) );
                    if( detail_row( "##gear", inspected_gear == entry.location ) ) {
                        inspected_gear = entry.location;
                    }
                    const ImVec2 min = ImGui::GetItemRectMin();
                    const ImVec2 max = ImGui::GetItemRectMax();
                    tree_row_label( min, max, min.x + 4 * scale, ( min.y + max.y ) / 2,
                                    equipment_name( *entry.location ), "", "", palette::text,
                                    " " + entry.location->damage_indicator() + entry.location->degradation_symbol() );
                    if( ImGui::IsItemHovered() ) {
                        ImGui::SetTooltip( "%s", entry.name.c_str() );
                    }
                    ImGui::PopID();
                }
            }
            if( !any ) {
                ImGui::TextWrapped( fp3d_ui::text( "No equipment in this section", "此范围没有装备" ) );
            }
        }

        void attributes_page( bool details ) {
            const char *names[] = { fp3d_ui::text( "Strength", "力量" ), fp3d_ui::text( "Dexterity", "敏捷" ), fp3d_ui::text( "Intelligence", "智力" ), fp3d_ui::text( "Perception", "感知" ) };
            const int current[] = { you.get_str(), you.get_dex(), you.get_int(), you.get_per() };
            const int base[] = { you.get_str_base(), you.get_dex_base(), you.get_int_base(), you.get_per_base() };
            if( details ) {
                const char *descriptions[] = {
                    fp3d_ui::text( "Affects melee damage, carry capacity, base HP, and actions that require strength.", "影响近战伤害、负重、基础生命值和需要蛮力的行动。" ),
                    fp3d_ui::text( "Affects melee accuracy, ranged aiming, and tasks that require precision.", "影响近战命中、远程瞄准和需要精细操作的行动。" ),
                    fp3d_ui::text( "Affects complex crafting and how efficiently you learn from reading.", "影响复杂制作以及从阅读中学习的效率。" ),
                    fp3d_ui::text( "Affects ranged attacks and your ability to spot things such as traps.", "影响远程射击与发现陷阱等事物的能力。" )
                };
                palette::title( names[inspected_stat] );
                ImGui::Text( fp3d_ui::text( "Current %d · Base %d", "当前 %d · 基础 %d" ), current[inspected_stat], base[inspected_stat] );
                ImGui::TextWrapped( "%s", descriptions[inspected_stat] );
                return;
            }
            for( int i = 0; i < 4; ++i ) {
                if( detail_row( string_format( "%s  %d", names[i], current[i] ).c_str(),
                                inspected_stat == i, 32 * scale ) ) {
                    inspected_stat = i;
                }
            }
        }

        void character_traits( bool details ) {
            const auto traits = you.get_mutations( false );
            const auto base = you.get_base_traits();
            if( std::find( traits.begin(), traits.end(), inspected_trait ) == traits.end() ) {
                inspected_trait = traits.empty() ? trait_id() : traits.front();
            }
            if( details ) {
                if( inspected_trait.is_null() ) {
                    ImGui::TextWrapped( fp3d_ui::text( "No traits to show", "暂无可查看的特质" ) );
                    return;
                }
                palette::title( you.mutation_name( inspected_trait ).c_str() );
                ImGui::TextUnformatted( !inspected_trait->activated ? fp3d_ui::text( "Passive", "被动" ) :
                                        you.has_active_mutation( inspected_trait ) ? fp3d_ui::text( "Active", "已启用" ) : fp3d_ui::text( "Inactive", "未启用" ) );
                cataimgui::draw_colored_text( you.mutation_desc( inspected_trait ), c_light_gray,
                                             ImGui::GetContentRegionAvail().x );
                if( inspected_trait->activated &&
                    yellow_button( fp3d_ui::text( "Open Mutation Actions", "打开变异操作" ) ) ) {
                    remembered_page = mutations_page;
                }
                return;
            }
            for( const auto &id : traits ) {
                const bool starting = std::find( base.begin(), base.end(), id ) != base.end();
                ImGui::PushID( id.str().c_str() );
                const std::string label = ( starting ? fp3d_ui::text( "Trait · ", "特质 · " ) : fp3d_ui::text( "Mutation · ", "变异 · " ) ) + you.mutation_name( id );
                if( detail_row( label.c_str(), inspected_trait == id ) ) {
                    inspected_trait = id;
                }
                ImGui::PopID();
            }
            if( traits.empty() ) {
                ImGui::TextDisabled( fp3d_ui::text( "No character traits", "暂无人物特质" ) );
            }
        }

        void character_section( int page, bool details ) {
            switch( page ) {
                case 0:
                    body_page( details );
                    break;
                case 1:
                    character_gear( details );
                    break;
                case 2:
                    attributes_page( details );
                    break;
                case 3:
                    character_traits( details );
                    break;
            }
        }

        void health() {
            const auto size = ImGui::GetContentRegionAvail();
            const float gap = ImGui::GetStyle().ItemSpacing.x;
            const float columns = size.x - gap * 2;
            const float height = std::max( 80.f, size.y - ImGui::GetFrameHeightWithSpacing() );
            if( ImGui::BeginChild( fp3d_ui::text( "Character Profile", "人物档案" ), ImVec2( columns * .25f, height ), true ) ) {
                character_profile();
            }
            ImGui::EndChild();
            ImGui::SameLine();
            if( ImGui::BeginChild( fp3d_ui::text( "Character Categories", "人物分类" ), ImVec2( columns * .42f, height ), true ) ) {
                const char *tabs[] = { fp3d_ui::text( "Body Condition", "身体状况" ), fp3d_ui::text( "Worn Equipment", "穿戴装备" ), fp3d_ui::text( "Core Stats", "基础属性" ), fp3d_ui::text( "Character Traits", "人物特质" ) };
                if( ImGui::GetContentRegionAvail().x < 330 * scale ) {
                    ImGui::SetNextItemWidth( -1 );
                    ImGui::Combo( "##人物分类", &character_page, tabs, 4 );
                    character_section( character_page, false );
                } else if( ImGui::BeginTabBar( fp3d_ui::text( "Character Categories", "人物分类" ) ) ) {
                    for( int i = 0; i < 4; ++i ) {
                        if( ImGui::BeginTabItem( tabs[i] ) ) {
                            character_page = i;
                            character_section( i, false );
                            ImGui::EndTabItem();
                        }
                    }
                    ImGui::EndTabBar();
                }
            }
            ImGui::EndChild();
            ImGui::SameLine();
            if( ImGui::BeginChild( fp3d_ui::text( "Character Details", "人物详情" ), ImVec2( 0, height ), true ) ) {
                palette::title( fp3d_ui::text( "Details", "详情" ) );
                character_section( character_page, true );
            }
            ImGui::EndChild();
            compatible( ACTION_PL_INFO, fp3d_ui::text( "Full Character Info (Classic)", "完整人物信息（原版）" ) );
        }
        void ability_pages() {
            palette::title( remembered_page == mutations_page ? fp3d_ui::text( "Mutations", "变异" ) :
                            remembered_page == bionics_page ? fp3d_ui::text( "Bionics", "仿生插件" ) : fp3d_ui::text( "Martial Arts", "武术" ) );
            const float height = std::max( 80.f, ImGui::GetContentRegionAvail().y - 55 * scale );
            ImGui::PushID( remembered_page );
            ImGui::BeginChild( fp3d_ui::text( "Ability Actions", "能力操作" ), ImVec2( 0, height ), true );
            if( remembered_page == mutations_page ) {
                const auto traits = you.get_functioning_mutations( false, true );
                if( traits.empty() ) {
                    ImGui::TextDisabled( fp3d_ui::text( "No mutations to show.", "没有可显示的变异。" ) );
                }
                for( const trait_id &id : traits ) {
                    ImGui::PushID( id.str().c_str() );
                    const bool active = you.has_active_mutation( id );
                    ImGui::TextWrapped( "%s · %s", you.mutation_name( id ).c_str(),
                                        active ? fp3d_ui::text( "Active", "已启用" ) : id->activated ? fp3d_ui::text( "Inactive", "未启用" ) : fp3d_ui::text( "Passive", "被动" ) );
                    if( id->activated ) {
                        const bool ready = fp3d_abilities::mutation_ready( you, id );
                        ImGui::BeginDisabled( !ready );
                        if( yellow_button( active ? fp3d_ui::text( "Deactivate", "停用" ) : fp3d_ui::text( "Activate", "启用" ) ) ) {
                            pending_ability = id;
                        }
                        ImGui::EndDisabled();
                        if( !ready ) {
                            ImGui::TextDisabled( fp3d_ui::text( "Activation requires more resources or a different condition.", "当前资源或状态不足以启用。" ) );
                        }
                    }
                    if( ImGui::TreeNode( fp3d_ui::text( "Mutation Details", "变异说明" ) ) ) {
                        cataimgui::draw_colored_text( you.mutation_desc( id ), c_white,
                                                     ImGui::GetContentRegionAvail().x );
                        ImGui::TreePop();
                    }
                    ImGui::Separator();
                    ImGui::PopID();
                }
            } else if( remembered_page == bionics_page ) {
                ImGui::Text( fp3d_ui::text( "Power %s / %s", "电量 %s / %s" ), units::display( you.get_power_level() ).c_str(),
                             units::display( you.get_max_power_level() ).c_str() );
                if( you.num_bionics() == 0 ) {
                    ImGui::TextDisabled( fp3d_ui::text( "No bionics installed.", "未安装仿生插件。" ) );
                }
                for( int i = 0; i < you.num_bionics(); ++i ) {
                    const bionic &bio = you.bionic_at_index( i );
                    const bionic_data &info = bio.info();
                    ImGui::PushID( static_cast<int>( bio.get_uid() ) );
                    ImGui::TextWrapped( "%s · %s", info.name.translated().c_str(),
                                        bio.powered ? fp3d_ui::text( "Active", "已启用" ) : info.activated ? fp3d_ui::text( "Inactive", "未启用" ) : fp3d_ui::text( "Passive", "被动" ) );
                    if( info.activated ) {
                        ImGui::Text( fp3d_ui::text( "Activation cost: %s", "启用消耗 %s" ), units::display( info.power_activate ).c_str() );
                        const char *blocked = nullptr;
                        if( !bio.powered ) {
                            if( bio.can_install_weapon() && !bio.has_weapon() ) {
                                blocked = fp3d_ui::text( "Install the bionic weapon first.", "请先安装仿生武器。" );
                            } else if( !you.enough_power_for( bio.id ) ) {
                                blocked = fp3d_ui::text( "Not enough power.", "电量不足。" );
                            }
                        }
                        ImGui::BeginDisabled( blocked != nullptr );
                        if( yellow_button( bio.powered ? fp3d_ui::text( "Deactivate", "停用" ) : fp3d_ui::text( "Activate", "启用" ) ) ) {
                            pending_ability = bionic_request{ bio.get_uid(), bionic_control::power };
                        }
                        ImGui::EndDisabled();
                        if( blocked ) {
                            ImGui::SameLine();
                            ImGui::TextDisabled( "%s", blocked );
                        }
                    }
                    if( bio.can_install_weapon() && !bio.powered &&
                        yellow_button( bio.has_weapon() ? fp3d_ui::text( "Unequip Weapon", "卸下武器" ) : fp3d_ui::text( "Equip Weapon", "安装武器" ) ) ) {
                        pending_ability = bionic_request{ bio.get_uid(), bionic_control::weapon };
                    }
                    if( !info.fuel_opts.empty() || info.is_remote_fueled ) {
                        if( bio.is_safe_fuel_on() ) {
                            ImGui::Text( fp3d_ui::text( "Power Saving: %.0f%%", "节能模式：%.0f%%" ), bio.get_safe_fuel_thresh() * 100 );
                        } else {
                            ImGui::TextUnformatted( fp3d_ui::text( "Power Saving: Off", "节能模式：关闭" ) );
                        }
                        if( yellow_button( fp3d_ui::text( "Toggle Power Saving", "切换节能模式" ) ) ) {
                            pending_ability = bionic_request{ bio.get_uid(), bionic_control::fuel };
                        }
                    }
                    if( ImGui::TreeNode( fp3d_ui::text( "Bionic Details", "插件说明" ) ) ) {
                        cataimgui::draw_colored_text( info.description.translated(), c_white,
                                                     ImGui::GetContentRegionAvail().x );
                        ImGui::TreePop();
                    }
                    ImGui::Separator();
                    ImGui::PopID();
                }
            } else {
                const auto &martial = *you.martial_arts_data;
                ImGui::TextWrapped( fp3d_ui::text( "Current Fighting Style: %s", "当前战斗方式：%s" ), martial.selected_style()->name.translated().c_str() );
                bool hands_free = martial.keep_hands_free;
                if( ImGui::Checkbox( fp3d_ui::text( "Keep Hands Free", "保持双手空闲" ), &hands_free ) ) {
                    pending_ability = hands_free;
                }
                ImGui::Separator();
                for( const matype_id &id : fp3d_abilities::available_styles( you ) ) {
                    ImGui::PushID( id.str().c_str() );
                    ImGui::TextWrapped( "%s", id->name.translated().c_str() );
                    const bool current = id == martial.selected_style();
                    ImGui::BeginDisabled( current );
                    if( yellow_button( current ? fp3d_ui::text( "In Use", "当前使用" ) : fp3d_ui::text( "Use This Style", "切换到此武术" ) ) ) {
                        pending_ability = id;
                    }
                    ImGui::EndDisabled();
                    if( ImGui::TreeNode( fp3d_ui::text( "Martial Art Details", "武术说明" ) ) ) {
                        cataimgui::draw_colored_text( id->description.translated(), c_white,
                                                     ImGui::GetContentRegionAvail().x );
                        ImGui::TreePop();
                    }
                    ImGui::Separator();
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();
            ImGui::PopID();
        }

        void execute_ability( const ability_request &request ) {
            const int moves = you.get_moves();
            const tripoint_abs_ms position = you.pos_abs();
            const auto turn = calendar::turn;
            bool close = false;
            ability_in_progress = true;
            const bool success = fp3d_abilities::execute( you, request, close );
            ability_in_progress = false;
            fp3d_compositor::set_input_context( "FP3D_PANEL" );
            const bool acted_in_world = you.get_moves() != moves || you.pos_abs() != position ||
                                        calendar::turn != turn || static_cast<bool>( you.activity );
            direct_action_completed |= acted_in_world;
            if( close || acted_in_world || you.is_dead_state() ) {
                is_open = false;
            }
            action_message = success ? "" : fp3d_ui::text( "Action not taken. Check the bionic or ability requirements and the game log.", "操作未执行，请查看插件或能力条件及游戏消息。" );
            if( is_open ) {
                refresh_character();
                refresh_items();
            }
        }

        void more() {
            palette::title( fp3d_ui::text( "More Features", "更多功能" ) );
            const float width = ImGui::GetContentRegionAvail().x;
            const float height = std::max( 100.0f, ImGui::GetContentRegionAvail().y - 85 * scale );
            ImGui::BeginChild( fp3d_ui::text( "More Categories", "更多分类" ), ImVec2( width * .23f, height ), true );
            const char *sections[] = { fp3d_ui::text( "Message Log", "消息日志" ), fp3d_ui::text( "Zones and Factions", "区域与阵营" ), fp3d_ui::text( "Vehicles and Activities", "车辆与活动" ), fp3d_ui::text( "Settings and Rules", "设置与规则" ), fp3d_ui::text( "Sidebar Information", "侧栏信息" ) };
            for( int i = 0; i < 5; ++i ) {
                if( ImGui::Selectable( sections[i], more_section == i ) ) {
                    more_section = i;
                }
            }
            ImGui::Separator();
            if( yellow_button( fp3d_ui::text( "Character and Skills", "人物与技能" ) ) ) {
                remembered_page = 1;
            }
            if( yellow_button( fp3d_ui::text( "Missions and Tracking", "任务与追踪" ) ) ) {
                remembered_page = 5;
            }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild( fp3d_ui::text( "More Content", "更多内容" ), ImVec2( 0, height ), true );
            if( more_section == 0 ) {
                if( !messages_loaded ) {
                    messages = Messages::recent_messages( 1000 );
                    std::reverse( messages.begin(), messages.end() );
                    for( auto &row : messages ) {
                        row.second = remove_color_tags( row.second );
                        auto preview = row.first + "  " + row.second;
                        std::replace( preview.begin(), preview.end(), '\n', ' ' );
                        std::replace( preview.begin(), preview.end(), '\r', ' ' );
                        message_previews.push_back( utf8_truncate( preview, 180 ) );
                    }
                    messages_loaded = true;
                }
                ImGui::Text( fp3d_ui::text( "Last %d messages / Newest first", "最近 %d 条 / 最新在前" ), static_cast<int>( messages.size() ) );
                ImGui::SetNextItemWidth( -1 );
                ImGui::InputTextWithHint( "##消息搜索", fp3d_ui::text( "Search messages", "搜索消息" ), &message_search );
                std::vector<size_t> filtered;
                for( size_t i = 0; i < messages.size(); ++i ) {
                    if( lcmatch( messages[i].second, message_search ) ) {
                        filtered.push_back( i );
                    }
                }
                if( std::find( filtered.begin(), filtered.end(), selected_message ) == filtered.end() ) {
                    selected_message = filtered.empty() ? messages.size() : filtered.front();
                }
                ImGui::BeginChild( fp3d_ui::text( "Message List", "消息列表" ), ImVec2( 0, height * .4f ), true );
                ImGui::SetWindowFontScale( scale );
                ImGuiListClipper clipper;
                clipper.Begin( static_cast<int>( filtered.size() ), ImGui::GetTextLineHeightWithSpacing() );
                while( clipper.Step() ) {
                    for( int n = clipper.DisplayStart; n < clipper.DisplayEnd; ++n ) {
                        const size_t index = filtered[n];
                        ImGui::PushID( static_cast<int>( index ) );
                        const auto position = ImGui::GetCursorScreenPos();
                        if( ImGui::Selectable( "##message", selected_message == index, 0,
                                               ImVec2( 0, ImGui::GetTextLineHeight() ) ) ) {
                            selected_message = index;
                        }
                        ImGui::GetWindowDrawList()->AddText( position, ImGui::GetColorU32( ImGuiCol_Text ),
                                                             message_previews[index].c_str() );
                        ImGui::PopID();
                    }
                }
                ImGui::EndChild();
                ImGui::BeginChild( fp3d_ui::text( "Message Details", "消息详情" ), ImVec2( 0, -45 * scale ), true );
                ImGui::SetWindowFontScale( scale );
                if( selected_message < messages.size() ) {
                    ImGui::TextUnformatted( messages[selected_message].first.c_str() );
                    ImGui::Separator();
                    ImGui::TextWrapped( "%s", messages[selected_message].second.c_str() );
                } else {
                    ImGui::TextDisabled( fp3d_ui::text( "No matching messages", "没有匹配的消息" ) );
                }
                ImGui::EndChild();
                compatible( ACTION_MESSAGES, fp3d_ui::text( "Full Message History (Classic)", "完整消息记录（原版兼容）" ) );
            } else if( more_section == 4 ) {
                const auto hud = fp3d_compositor::hud_data();
                ImGui::TextUnformatted( fp3d_ui::text( "Classic Sidebar Information", "原版右侧栏信息" ) );
                ImGui::Separator();
                ImGui::Text( fp3d_ui::text( "Status: %s", "状态：%s" ), hud.status.c_str() );
                ImGui::Text( fp3d_ui::text( "Time: %s", "时间：%s" ), hud.day_time.c_str() );
                ImGui::Text( fp3d_ui::text( "Temperature: %s", "温度：%s" ), hud.temperature.c_str() );
                ImGui::Text( fp3d_ui::text( "Mission: %s", "任务：%s" ), hud.mission.c_str() );
                ImGui::Separator();
                palette::title( fp3d_ui::text( "Hotbar", "快捷栏" ) );
                for( size_t i = 0; i < hud.slots.size(); ++i ) {
                    ImGui::Text( "%d  %s", static_cast<int>( i + 1 ), hud.slots[i].c_str() );
                }
                ImGui::Separator();
                palette::title( fp3d_ui::text( "Recent Messages", "最近消息" ) );
                for( const auto &message : hud.messages ) {
                    ImGui::TextWrapped( "%s", message.text.c_str() );
                }
            } else {
                ImGui::TextUnformatted( fp3d_ui::text( "These features open their classic menus.", "本组功能使用原版兼容界面" ) );
                ImGui::Separator();
                if( more_section == 1 ) {
                    compatible( ACTION_MORALE, fp3d_ui::text( "Morale Details", "士气详情" ) );
                    compatible( ACTION_ZONES, fp3d_ui::text( "Zone Manager", "区域管理" ) );
                    compatible( ACTION_FACTIONS, fp3d_ui::text( "Faction Information", "阵营信息" ) );
                } else if( more_section == 2 ) {
                    compatible( ACTION_CONTROL_VEHICLE, fp3d_ui::text( "Vehicle Controls", "车辆控制" ) );
                    compatible( ACTION_WAIT, fp3d_ui::text( "Wait", "等待" ) );
                    compatible( ACTION_SLEEP, fp3d_ui::text( "Sleep", "睡眠" ) );
                    compatible( ACTION_READ, fp3d_ui::text( "Read", "阅读" ) );
                    compatible( ACTION_DIARY, fp3d_ui::text( "Diary", "日记" ) );
                    compatible( ACTION_ACTIONMENU, fp3d_ui::text( "Full Action List", "完整行动列表" ) );
                } else {
                    compatible( ACTION_KEYBINDINGS, fp3d_ui::text( "2D / 3D Keybindings", "2D / 3D 按键设置" ) );
                    ImGui::Separator();
                    ImGui::TextUnformatted( fp3d_ui::text( "3D Interact / Pickup Hold Time", "3D互动 / 拾取长按时间" ) );
                    auto &gestures = fp3d_input::world_gestures();
                    int hold_delay = static_cast<int>( gestures.hold_delay() );
                    ImGui::SetNextItemWidth( -1 );
                    if( ImGui::SliderInt( "##3D长按时间", &hold_delay, 100, 1000, fp3d_ui::text( "%d ms", "%d 毫秒" ) ) ) {
                        gestures.set_hold_delay( hold_delay );
                    }
                    if( yellow_button( fp3d_ui::text( "Reset to 250 ms", "恢复250毫秒" ) ) ) {
                        gestures.set_hold_delay( 250 );
                    }
                    ImGui::TextWrapped( fp3d_ui::text( "Applies for this session to the interact and pickup hold duration only.", "本次启动期间有效；只调整互动和拾取的长按识别。" ) );
                    ImGui::Separator();
                    compatible( ACTION_OPTIONS, fp3d_ui::text( "Game Settings", "游戏设置" ) );
                    compatible( ACTION_AUTOPICKUP, fp3d_ui::text( "Auto Pickup Rules", "自动拾取规则" ) );
                    compatible( ACTION_AUTONOTES, fp3d_ui::text( "Auto Note Rules", "自动标记规则" ) );
                    compatible( ACTION_SAFEMODE, fp3d_ui::text( "Safe Mode Rules", "安全模式规则" ) );
                    compatible( ACTION_COLOR, fp3d_ui::text( "Color Settings", "颜色设置" ) );
                    compatible( ACTION_WORLD_MODS, fp3d_ui::text( "Active World Mods", "当前世界模组" ) );
                    compatible( ACTION_HELP, fp3d_ui::text( "Help", "帮助" ) );
                }
            }
            ImGui::EndChild();
        }
        void bestiary_page() {
            if( !bestiary_loaded ) {
                bestiary = fp3d_bestiary::load_catalog();
                bestiary_loaded = true;
            }
            palette::title( fp3d_ui::text( "Bestiary / Creatures Loaded in This World", "怪物图鉴 / 当前世界已加载的怪物" ) );
            ImGui::SameLine();
            ImGui::TextDisabled( fp3d_ui::text( "(%d types, including animals, machines, and mod creatures)", "(%d 种，包含动物、机械与模组生物)" ), static_cast<int>( bestiary.size() ) );
            ImGui::SetNextItemWidth( std::min( 450 * scale, ImGui::GetContentRegionAvail().x ) );
            ImGui::InputTextWithHint( "##图鉴搜索", fp3d_ui::text( "Search localized names or monster IDs", "搜索当前语言的怪物名称或 monster ID" ), &bestiary_search );

            std::array<int, 12> counts{};
            counts[0] = static_cast<int>( bestiary.size() );
            std::vector<size_t> filtered;
            filtered.reserve( bestiary.size() );
            for( size_t i = 0; i < bestiary.size(); ++i ) {
                const auto &entry = bestiary[i];
                ++counts[entry.category];
                if( ( bestiary_category == 0 || entry.category == bestiary_category ) &&
                    ( bestiary_search.empty() || lcmatch( entry.name, bestiary_search ) ||
                      lcmatch( entry.id, bestiary_search ) ) ) {
                    filtered.push_back( i );
                }
            }

            const ImVec2 area = ImGui::GetContentRegionAvail();
            const bool narrow = area.x < 800 * scale;
            if( narrow ) {
                ImGui::SetNextItemWidth( -1 );
                if( ImGui::BeginCombo( "##图鉴分类", fp3d_bestiary::category_name( bestiary_category ) ) ) {
                    for( int category = 0; category < 12; ++category ) {
                        const std::string label = std::string( fp3d_bestiary::category_name( category ) ) +
                                                  " (" + std::to_string( counts[category] ) + ")";
                        if( ImGui::Selectable( label.c_str(), bestiary_category == category ) ) {
                            bestiary_category = category;
                        }
                    }
                    ImGui::EndCombo();
                }
            } else {
                ImGui::BeginChild( fp3d_ui::text( "Bestiary Categories", "图鉴分类" ), ImVec2( 155 * scale, area.y ), true );
                for( int category = 0; category < 12; ++category ) {
                    const std::string label = std::string( fp3d_bestiary::category_name( category ) ) +
                                              " (" + std::to_string( counts[category] ) + ")";
                    if( ImGui::Selectable( label.c_str(), bestiary_category == category ) ) {
                        bestiary_category = category;
                    }
                }
                ImGui::EndChild();
                ImGui::SameLine();
            }

            if( !filtered.empty() && std::none_of( filtered.begin(), filtered.end(), [&]( size_t index ) {
            return bestiary[index].id == bestiary_selected_id;
            } ) ) {
                bestiary_selected_id = bestiary[filtered.front()].id;
            }

            const ImVec2 content = ImGui::GetContentRegionAvail();
            const bool vertical = content.x < 640 * scale;
            const float list_height = vertical ? std::max( 95.f, content.y * .38f ) : content.y;
            ImGui::BeginChild( fp3d_ui::text( "Creature List", "怪物目录" ), ImVec2( vertical ? 0 : content.x * .39f, list_height ), true );
            ImGui::Text( fp3d_ui::text( "%d results", "筛选结果 %d" ), static_cast<int>( filtered.size() ) );
            ImGui::Separator();
            if( filtered.empty() ) {
                ImGui::TextDisabled( fp3d_ui::text( "No matching creatures", "没有匹配的怪物" ) );
            }
            // Use the base game's saved kill tracker, keyed by monster type ID.
            // This includes kills credited to the player and their followers.
            const kill_tracker &kill_stats = g->get_kill_tracker();
            const float line_height = ImGui::GetTextLineHeightWithSpacing();
            const float row_height = line_height * 2 + 6 * scale;
            ImGuiListClipper clipper;
            clipper.Begin( static_cast<int>( filtered.size() ), row_height + ImGui::GetStyle().ItemSpacing.y );
            while( clipper.Step() ) {
                for( int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row ) {
                    const auto &entry = bestiary[filtered[row]];
                    ImGui::PushID( entry.id.c_str() );
                    if( ImGui::Selectable( "##怪物", bestiary_selected_id == entry.id, 0,
                                           ImVec2( 0, row_height ) ) ) {
                        bestiary_selected_id = entry.id;
                    }
                    const ImVec2 item_min = ImGui::GetItemRectMin();
                    ImDrawList *draw = ImGui::GetWindowDrawList();
                    draw->AddText( ImVec2( item_min.x + 6 * scale, item_min.y + 2 * scale ),
                                   ImGui::GetColorU32( ImGuiCol_Text ), entry.name.c_str() );
                    const std::string count_text = fp3d_ui::text( "Kills: ", "击杀数：" ) +
                                                   std::to_string( kill_stats.kill_count( entry.type->id ) );
                    draw->AddText( ImVec2( item_min.x + 6 * scale,
                                            item_min.y + 2 * scale + line_height ),
                                   palette::danger, count_text.c_str() );
                    if( ImGui::IsItemHovered() ) {
                        ImGui::SetTooltip( "%s", entry.id.c_str() );
                    }
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();

            if( !vertical ) {
                ImGui::SameLine();
            }
            ImGui::BeginChild( fp3d_ui::text( "Creature Profile", "怪物档案" ), ImVec2( 0, 0 ), true );
            const auto selected = std::find_if( bestiary.begin(), bestiary.end(), [&]( const auto &entry ) {
                return entry.id == bestiary_selected_id;
            } );
            if( selected != bestiary.end() &&
                std::find( filtered.begin(), filtered.end(), static_cast<size_t>( selected - bestiary.begin() ) ) != filtered.end() ) {
                const mtype &mon = *selected->type;
                if( bestiary_icon_id != selected->id ) {
                    fp3d_snapshot::sprite sprite;
                    sprite.kind = fp3d_snapshot::sprite_kind::monster;
                    sprite.id = selected->id;
                    bestiary_icon = fp3d_materials::item_icon( sprite );
                    bestiary_icon_id = selected->id;
                }
                if( bestiary_icon ) {
                    ImGui::Image( reinterpret_cast<ImTextureID>( bestiary_icon.get() ),
                                  ImVec2( 110 * scale, 110 * scale ) );
                    ImGui::SameLine();
                }
                ImGui::BeginGroup();
                ImGui::TextWrapped( "%s", selected->name.c_str() );
                ImGui::TextColored( palette::color( palette::danger ),
                                    fp3d_ui::text( "Kills: %d", "击杀数：%d" ), kill_stats.kill_count( mon.id ) );
                ImGui::TextDisabled( "%s", selected->id.c_str() );
                ImGui::Text( fp3d_ui::text( "Category: %s", "分类：%s" ), fp3d_bestiary::category_name( selected->category ) );
                ImGui::EndGroup();
                ImGui::Separator();
                const std::string description = remove_color_tags( mon.get_description() );
                ImGui::TextWrapped( "%s", description.empty() ? fp3d_ui::text( "This creature has no description.", "此怪物没有说明文本。" ) : description.c_str() );
                ImGui::Separator();
                ImGui::Text( fp3d_ui::text( "HP %d     Speed %d", "生命值 %d     速度 %d" ), mon.hp, mon.speed );
                ImGui::Text( fp3d_ui::text( "Difficulty %d     Aggression %d", "内部难度 %d     攻击倾向 %d" ), mon.difficulty, mon.agro );
                ImGui::Text( fp3d_ui::text( "Melee Skill %d     Dodge %d", "近战技能 %d     闪避 %d" ), mon.melee_skill, mon.sk_dodge );
                ImGui::Text( fp3d_ui::text( "Day Vision %d     Night Vision %d", "日间视觉 %d     夜间视觉 %d" ), mon.vision_day, mon.vision_night );
                ImGui::TextWrapped( fp3d_ui::text( "Default Faction: %s", "默认阵营：%s" ), mon.default_faction.str().c_str() );
                if( !mon.special_attacks_names.empty() ) {
                    ImGui::Separator();
                    ImGui::TextUnformatted( fp3d_ui::text( "Special Attacks / Behavior IDs", "特殊攻击 / 行为标识" ) );
                    for( const std::string &ability : mon.special_attacks_names ) {
                        ImGui::BulletText( "%s", ability.c_str() );
                    }
                }
                ImGui::Separator();
                ImGui::TextDisabled( fp3d_ui::text( "Stats come from this world's loaded creature definitions, including mod overrides and inherited data.", "数值来自当前世界加载完成后的怪物定义；包含模组覆盖、JSON 继承。" ) );
                ImGui::TextDisabled( fp3d_ui::text( "Browsing costs no turns. Listed HP is a base stat, not the health of an individual creature.", "此页仅供查询，不消耗回合；不代表当前目标的实时生命值。" ) );
            } else {
                ImGui::TextDisabled( fp3d_ui::text( "Select a creature on the left to see its profile.", "从左侧列表选择一个怪物以查看资料。" ) );
            }
            ImGui::EndChild();
        }

        void sidebar_page() {
            const auto hud = fp3d_compositor::hud_data();
            panel_manager &manager = panel_manager::get_manager();
            ImGui::BeginChild( fp3d_ui::text( "Sidebar Information Contents", "侧栏信息内容" ), ImVec2( 0, 0 ), true );
            palette::title( fp3d_ui::text( "Classic Sidebar Information", "原版右侧栏信息" ) );
            bool show_minimap = false;
            if( manager.get_width_left() + manager.get_width_right() > 0 ) {
                const panel_layout &layout = manager.get_current_layout();
                ImGui::TextDisabled( "%s", layout.name().c_str() );
                for( const window_panel &panel : layout.panels() ) {
                    if( !panel.toggle || !panel.render() ) {
                        continue;
                    }
                    if( panel.get_id() == "Map" ) {
                        show_minimap = panel.get_height() > 0;
                        continue;
                    }
                    if( !panel.get_widget().is_valid() ) {
                        continue;
                    }
                    // Reuse current sidebar widget values, conditions, colors and ordering.
                    // The copy keeps this tab from mutating the original sidebar's cached height.
                    widget row = panel.get_widget().obj();
                    const unsigned width = std::max( 1, panel.get_width() - 2 );
                    const std::string value = row.layout( you, width, row._label_width );
                    if( !value.empty() ) {
                        cataimgui::draw_colored_text( value, c_light_gray );
                    }
                }
            } else {
                ImGui::TextDisabled( fp3d_ui::text( "The classic sidebar hasn't loaded yet.", "原版侧栏尚未加载。" ) );
            }
            if( !hud.mission.empty() ) {
                ImGui::Separator();
                ImGui::TextWrapped( fp3d_ui::text( "Mission Target: %s", "任务目标：%s" ), hud.mission.c_str() );
            }
            ImGui::Separator();
            palette::title( fp3d_ui::text( "Hotbar", "快捷栏" ) );
            for( size_t i = 0; i < hud.slots.size(); ++i ) {
                ImGui::TextWrapped( "%d  %s", static_cast<int>( i + 1 ), hud.slots[i].c_str() );
            }
            if( show_minimap && tilecontext ) {
                constexpr int map_width = 320;
                constexpr int map_height = 192;
                if( !sidebar_minimap ) {
                    sidebar_minimap = CreateTexture( get_sdl_renderer(), SDL_PIXELFORMAT_ARGB8888,
                                                     SDL_TEXTUREACCESS_TARGET, map_width, map_height );
                }
                if( sidebar_minimap ) {
                    if( !sidebar_minimap_ready ) {
                        tilecontext->draw_minimap( point::zero, you.pos_bub( here ),
                                                   map_width, map_height, sidebar_minimap.get() );
                        sidebar_minimap_ready = true;
                    }
                    ImGui::Separator();
                    palette::title( fp3d_ui::text( "Pixel Minimap", "像素小地图" ) );
                    const float width = std::min( map_width * scale, ImGui::GetContentRegionAvail().x );
                    ImGui::Image( reinterpret_cast<ImTextureID>( sidebar_minimap.get() ),
                                  ImVec2( width, width * map_height / map_width ) );
                }
            }
            ImGui::Separator();
            palette::title( fp3d_ui::text( "Recent Messages", "最近消息" ) );
            for( const auto &message : Messages::recent_messages_with_color( 100 ) ) {
                cataimgui::draw_colored_text( message.timestamp + "  " + message.text,
                                             message.color, ImGui::GetContentRegionAvail().x );
            }
            ImGui::EndChild();
        }
        void compatible( action_id action, const char *label ) {
            if( yellow_button( label ) ) {
                if( direct_action_completed ) {
                    action_message = fp3d_ui::text( "Close the panel first to finish pending placement actions.", "请先关闭面板并结算已完成的放置操作。" );
                    return;
                }
                fp3d_inventory::operation request;
                request.kind = fp3d_inventory::operation_kind::native;
                request.native_action = action;
                result = std::move( request );
                is_open = false;
            }
        }
    protected:
        cataimgui::bounds get_bounds() override {
            const auto size = ImGui::GetIO().DisplaySize;
            return { size.x * .025f, size.y * .035f, size.x * .95f, size.y * .93f };
        }
        void draw_controls() override {
            const auto size = ImGui::GetContentRegionAvail();
            scale = 1 + scale_choice * .25f;
            ImGui::SetWindowFontScale( scale );
            if( !action_message.empty() ) {
                ImGui::TextColored( palette::color( palette::accent ), "%s", action_message.c_str() );
            }
            const char *pages[] = { fp3d_ui::text( "Inventory", "背包" ), fp3d_ui::text( "Character", "人物" ), fp3d_ui::text( "Crafting", "制作" ), fp3d_ui::text( "Construction", "建造" ), fp3d_ui::text( "Map", "地图" ), fp3d_ui::text( "Missions", "任务" ), fp3d_ui::text( "Companions", "队友" ), fp3d_ui::text( "More", "更多" ), fp3d_ui::text( "Sidebar", "侧栏" ), fp3d_ui::text( "Mutations", "变异" ), fp3d_ui::text( "Bionics", "仿生插件" ), fp3d_ui::text( "Martial Arts", "武术" ), fp3d_ui::text( "Bestiary", "图鉴" ) };
            ImGui::SetNextItemWidth( 105 * scale );
            ImGui::Combo( fp3d_ui::text( "UI Scale", "界面缩放" ), &scale_choice, "100%\0" "125%\0" "150%\0" );
            if( pickup_mode || ( !crafting_position && remembered_page == 0 ) ) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth( 95 * scale );
                ImGui::Combo( fp3d_ui::text( "Sort", "排序" ), &sort_order, fp3d_ui::text( "Name\0Weight\0Volume\0", "名称\0重量\0体积\0" ) );
            }
            const bool inline_pickup_title = pickup_mode && size.x >= 560 * scale;
            if( inline_pickup_title ) {
                ImGui::SameLine();
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored( palette::color( palette::heading ), fp3d_ui::text( "Pick Up Items", "拾取物品" ) );
            }
            ImGui::SameLine( ImGui::GetWindowWidth() - 43 * scale );
            if( yellow_button( "X", ImVec2( 28 * scale, 0 ) ) ) {
                is_open = false;
                return;
            }
            ImGui::Separator();
            if( pickup_mode && !inline_pickup_title ) {
                palette::title( fp3d_ui::text( "Pick Up Items", "拾取物品" ) );
            }
            if( crafting_position ) {
                palette::title( fp3d_ui::text( "Quick Crafting", "简易制作" ) );
            }
            const bool show_pages = !pickup_mode && !crafting_position;
            const bool compact_navigation = size.x < 800 * scale;
            if( show_pages && compact_navigation ) {
                ImGui::SetNextItemWidth( -1 );
                if( ImGui::BeginCombo( "##生存栏目", pages[remembered_page] ) ) {
                    for( int i = 0; i <= bestiary_page_index; ++i ) {
                        if( ImGui::Selectable( pages[i], remembered_page == i ) ) {
                            remembered_page = i;
                        }
                        if( remembered_page == i ) {
                            ImGui::SetItemDefaultFocus();
                        }
                    }
                    ImGui::EndCombo();
                }
            }
            for( int i = 0; show_pages && !compact_navigation && i <= bestiary_page_index; ++i ) {
                const float icon_size = ImGui::GetFontSize() * .65f;
                const std::string label = "   " + std::string( pages[i] );
                const float tab_width = ImGui::CalcTextSize( label.c_str() ).x + 13 * scale;
                if( i && ImGui::GetItemRectMax().x + tab_width + ImGui::GetStyle().ItemSpacing.x <
                    ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x ) {
                    ImGui::SameLine();
                }
                if( ImGui::Selectable( label.c_str(), remembered_page == i, 0,
                                       ImVec2( tab_width, ImGui::GetFrameHeight() ) ) ) {
                    remembered_page = i;
                }
                const ImVec2 min = ImGui::GetItemRectMin();
                const ImVec2 max = ImGui::GetItemRectMax();
                const ImVec2 center( min.x + icon_size * .74f, ( min.y + max.y ) / 2 );
                const bool active = remembered_page == i;
                ImDrawList *draw = ImGui::GetWindowDrawList();
                draw->AddNgon( center, icon_size * .48f, active ? palette::accent : palette::text,
                               4 + i % 4 );
                if( active ) {
                    draw->AddLine( ImVec2( min.x, max.y - 1 ), ImVec2( max.x, max.y - 1 ),
                                   palette::accent, 2 * scale );
                }
            }
            if( !inline_pickup_title ) {
                ImGui::Separator();
            }
            if( pickup_mode || ( !crafting_position && remembered_page == 0 ) ) {
                inventory_page();
            } else if( crafting_position ) {
                crafting();
            } else if( remembered_page == 1 ) {
                health();
            } else if( remembered_page == 3 ) {
                construction();
            } else if( remembered_page == 5 || remembered_page == 6 ) {
                journal_page( remembered_page == 6 );
            } else if( remembered_page == 2 ) {
                crafting();
            } else if( remembered_page == 4 ) {
                map_page();
            } else if( remembered_page == 7 ) {
                more();
            } else if( remembered_page == bestiary_page_index ) {
                bestiary_page();
            } else if( remembered_page >= mutations_page ) {
                ability_pages();
            } else {
                sidebar_page();
            }
            if( open_use ) {
                ImGui::OpenPopup( fp3d_ui::text( "Use Item", "使用物品" ) );
                open_use = false;
            }
            if( ImGui::IsPopupOpen( fp3d_ui::text( "Use Item", "使用物品" ) ) ) {
                std::vector<std::string> text;
                std::vector<std::string> buttons;
                if( use_item ) {
                    text.emplace_back( remove_color_tags( use_item->tname() ) );
                    if( item_uses.empty() ) {
                        text.emplace_back( fp3d_ui::text( "This item has no directly available actions.", "此物品没有可直接调用的用途。" ) );
                    }
                    for( const auto &option : item_uses ) {
                        buttons.emplace_back( option.name );
                        if( !option.description.empty() ) {
                            text.emplace_back( remove_color_tags( option.description ) );
                        }
                    }
                } else {
                    text.emplace_back( fp3d_ui::text( "This item is no longer available.", "物品已失效或已移走。" ) );
                }
                const float extra = ImGui::GetFrameHeight() + 4 * ImGui::GetStyle().ItemSpacing.y + 4;
                place_inventory_popup( inventory_popup_size( text, buttons, 220, 620, extra,
                                       38 * scale ) );
            }
            if( ImGui::BeginPopupModal( fp3d_ui::text( "Use Item", "使用物品" ), nullptr,
                                        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings ) ) {
                set_inventory_font_scale();
                if( use_item ) {
                    ImGui::TextWrapped( "%s", remove_color_tags( use_item->tname() ).c_str() );
                    ImGui::Separator();
                    if( item_uses.empty() ) { ImGui::TextWrapped( fp3d_ui::text( "This item has no directly available actions.", "此物品没有可直接调用的用途。" ) ); }
                    for( size_t i = 0; i < item_uses.size(); ++i ) {
                        const auto &option = item_uses[i];
                        ImGui::PushID( static_cast<int>( i ) );
                        ImGui::BeginDisabled( !option.enabled );
                        if( yellow_button( option.name.c_str(), ImVec2( -1, 38 * scale ) ) ) {
                            fp3d_inventory::operation action;
                            action.kind = fp3d_inventory::operation_kind::use;
                            action.items.emplace_back( use_item, 1 );
                            action.use_method = option.method;
                            action.activate_relic = option.relic;
                            result = std::move( action );
                            is_open = false;
                            ImGui::CloseCurrentPopup();
                        }
                        ImGui::EndDisabled();
                        if( !option.description.empty() ) { ImGui::TextWrapped( "%s", remove_color_tags( option.description ).c_str() ); }
                        ImGui::PopID();
                    }
                } else { ImGui::TextWrapped( fp3d_ui::text( "This item is no longer available.", "物品已失效或已移走。" ) ); }
                ImGui::Separator();
                if( yellow_button( fp3d_ui::text( "Back", "返回" ) ) || ImGui::IsKeyPressed( ImGuiKey_Escape ) ) { ImGui::CloseCurrentPopup(); }
                ImGui::EndPopup();
            }
            if( open_details ) {
                ImGui::OpenPopup( fp3d_ui::text( "Item Details", "物品详情" ) );
                details_open = true;
                open_details = false;
            }
            if( ImGui::IsPopupOpen( fp3d_ui::text( "Item Details", "物品详情" ) ) ) {
                const float extra = ImGui::GetFrameHeight() + 3 * ImGui::GetStyle().ItemSpacing.y + 4;
                place_inventory_popup( inventory_popup_size( { details_text }, {}, 300, 700,
                                       extra, 0 ) );
            }
            if( ImGui::BeginPopupModal( fp3d_ui::text( "Item Details", "物品详情" ), &details_open,
                                        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings ) ) {
                set_inventory_font_scale();
                ImGui::BeginChild( fp3d_ui::text( "Properties", "属性" ), ImVec2( 0, -ImGui::GetFrameHeight() -
                                  ImGui::GetStyle().ItemSpacing.y ) );
                set_inventory_font_scale();
                ImGui::TextWrapped( "%s", details_text.c_str() );
                ImGui::EndChild();
                if( yellow_button( fp3d_ui::text( "Back", "返回" ) ) || !details_open ) {
                    details_open = false;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            if( pickup_mode || ( !crafting_position && remembered_page == 0 ) ) {
                ImGui::TextWrapped( "%s", pickup_mode ?
                                    fp3d_ui::text( "Left-drag to box-select · Drag selected items · Shift to multi-select · Right-click for actions · Esc or Tab to close", "左键按住框选 · 从已选物品拖放 · Shift 多选 · 右键操作 · Esc 或 Tab 返回" ) :
                                    fp3d_ui::text( "Left-drag to box-select · Drag selected items · Double-click for details · Shift to multi-select · Right-click for actions · Esc or Tab to close", "左键按住框选 · 从已选物品拖放 · 双击详情 · Shift 多选 · 右键操作 · Esc 或 Tab 返回" ) );
            }
        }
    public:
        void draw() override {
            if( ability_in_progress ) {
                return;
            }
            ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
            const bool live_pickup_background = pickup_mode ||
                                                ( !crafting_position && remembered_page == 0 && pickup_source_index != 0 );
            if( background && !live_pickup_background && !fp3d_compositor::player_panel_view() &&
                fp3d_compositor::controls() == fp3d_input::mode::first_person_3d ) {
                ImGui::GetBackgroundDrawList()->AddImage( ( ImTextureID )( intptr_t )background.get(),
                        ImVec2( 0, 0 ), ImGui::GetIO().DisplaySize, ImVec2( 0, 1 ), ImVec2( 1, 0 ) );
            }
            const bool survival_menu = !pickup_mode && !crafting_position;
            const bool shared_transparency = !crafting_position;
            const bool view_3d = fp3d_compositor::view_3d();
            const int transparency = shared_transparency ?
                                     get_option<int>( fp3d_survival_transparency::option ) : 0;
            const float opacity = shared_transparency ?
                                  fp3d_survival_transparency::window_opacity( transparency ) :
                                  ( view_3d ? .78f : 1.f );
            const palette::scoped_theme theme( opacity );
            auto child_background = palette::color( palette::panel );
            child_background.w = shared_transparency ?
                                 fp3d_survival_transparency::child_opacity( transparency ) :
                                 ( view_3d ? .60f : 1.f );
            surface_opacity = shared_transparency ? child_background.w : 1.f;
            const scoped_surface_opacity translucent_surfaces( surface_opacity,
                    shared_transparency ? opacity : 1.f );
            ImGui::PushStyleColor( ImGuiCol_ChildBg, child_background );
            const float ui_scale = 1 + scale_choice * .25f;
            ImGui::PushStyleVar( ImGuiStyleVar_DisabledAlpha, .75f );
            ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 14 * ui_scale, 12 * ui_scale ) );
            ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2( 7 * ui_scale, 5 * ui_scale ) );
            ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2( 8 * ui_scale, 6 * ui_scale ) );
            ImGui::PushStyleVar( ImGuiStyleVar_FrameRounding, 3.f );
            ImGui::PushStyleVar( ImGuiStyleVar_ChildRounding, 4.f );
            ImGui::PushStyleVar( ImGuiStyleVar_ScrollbarRounding, 3.f );
            if( survival_menu ) {
                auto outline = palette::color( palette::accent );
                outline.w = .72f;
                ImGui::PushStyleColor( ImGuiCol_Border, outline );
                ImGui::PushStyleVar( ImGuiStyleVar_WindowBorderSize, 1.5f * ui_scale );
                ImGui::PushStyleVar( ImGuiStyleVar_ChildBorderSize, 1.f * ui_scale );
                ImGui::PushStyleVar( ImGuiStyleVar_PopupBorderSize, 1.f * ui_scale );
            }
            ImGui::BeginDisabled( activity_pending || native_prompt_open );
            cataimgui::window::draw();
            ImGui::EndDisabled();
            if( survival_menu ) {
                ImGui::PopStyleVar( 3 );
                ImGui::PopStyleColor();
            }
            ImGui::PopStyleVar( 7 );
            ImGui::PopStyleColor();
        }
        void refresh_character() {
            const scoped_rng_restore preserve;
            portrait_checked = false;
            needs.clear();
            effects.clear();
            skills.clear();
            const auto add_need = [&]( const char *label, const std::pair<std::string, nc_color> &value ) {
                needs.emplace_back( label, value.first.empty() ? "—" : remove_color_tags( value.first ) );
            };
            const auto hunger = display::hunger_text_color( you );
            if( hunger.first == _( "ERROR!" ) ) {
                needs.emplace_back( fp3d_ui::text( "Hunger", "饥饿" ), std::to_string( you.get_hunger() ) );
            } else {
                add_need( fp3d_ui::text( "Hunger", "饥饿" ), hunger );
            }
            add_need( fp3d_ui::text( "Thirst", "口渴" ), display::thirst_text_color( you ) );
            add_need( fp3d_ui::text( "Sleepiness", "困倦" ), display::sleepiness_text_color( you ) );
            add_need( fp3d_ui::text( "Pain", "疼痛" ), display::pain_text_color( you ) );
            for( const auto &reference : you.get_effects() ) {
                const effect &status = reference.get();
                auto name = remove_color_tags( status.disp_name() );
                if( name.empty() ) {
                    continue;
                }
                effects.emplace_back( std::move( name ), remove_color_tags( status.disp_desc() ) );
            }
            const auto levels = you.get_all_skills();
            for( const Skill &skill : Skill::skills ) {
                if( skill.is_contextual_skill() ) {
                    continue;
                }
                const auto &level = levels.get_skill_level_object( skill.ident() );
                skills.push_back( { skill.name(), skill.description(), level.level(), level.knowledgeLevel(), level.exercise() } );
            }
            std::sort( skills.begin(), skills.end(), []( const auto & a, const auto & b ) {
                return a.name < b.name;
            } );
        }
        void refresh_items() {
            refresh_character();
            journal_loaded = false;
            map_loaded = false;
            you.invalidate_crafting_inventory();
            recipes_loaded = false;
            projects_loaded = false;
            view = fp3d_inventory::capture( you, here, pickup_target, true );
            refresh_pickup_sources();
        }
        panel( avatar &player, map &current_map, bool nearby,
               int initial_page, item_location initial_use = {},
               std::optional<tripoint_abs_ms> pickup_position = std::nullopt ) : cataimgui::window( fp3d_ui::text( "Survival Menu", "生存面板" ),
                           ImGuiWindowFlags_NoTitleBar ),
            you( player ), here( current_map ),
            view( fp3d_inventory::capture( player, current_map, pickup_position, true ) ),
            pickup_target( pickup_position ), pickup_mode( nearby || pickup_position.has_value() ),
            background( fp3d_compositor::copy_view() ) {
            // Keep ImGui popup windows above their parent panel.
            force_to_back = true;
            use_default_theme = false;
            window_flags &= ~ImGuiWindowFlags_NoBringToFrontOnFocus;
            if( initial_use ) {
                use_item = initial_use;
                item_uses = fp3d_inventory::use_options( use_item, you, here );
                open_use = true;
            }
            if( initial_page >= 0 ) {
                remembered_page = std::clamp( initial_page, 0, bestiary_page_index );
            }
            refresh_character();
            refresh_pickup_sources();
            if( nearby ) {
                remembered_page = 0;
            }
            if( nearby || pickup_target ) {
                small_tab = 2;
            }
        }
        bool waiting() const { return activity_pending; }
        ~panel() override {
            fp3d_compositor::set_pickup_highlight( std::nullopt );
        }
        void set_crafting_position( std::optional<tripoint_abs_ms> position ) {
            crafting_position = position;
        }
        void show_thinking() {
            thinking_pose = true;
        }
        void resume() {
            activity_pending = false;
            direct_action_completed = false;
            result.reset();
            selected.clear();
            refresh_items();
        }
        std::optional<fp3d_inventory::operation> run() {
            showing_panel = true;
            update_player_pose();
            on_out_of_scope restore_pose( [&]() {
                showing_panel = false;
                fp3d_compositor::set_player_panel_pose( false );
            } );
            input_context context( "FP3D_PANEL", keyboard_mode::keycode );
            context.register_action( "QUIT" );
            // Close on the same physical Tab used to open the survival panel.
            context.register_action( "FP3D_PANEL" );
            context.register_action( "ANY_INPUT" );
            context.register_action( "SELECT" );
            context.register_action( "MOUSE_MOVE" );
            context.register_action( "HELP_KEYBINDINGS" );
            const auto profile = fp3d_compositor::controls() == fp3d_input::mode::modern_2d ?
                                 fp3d_input::modern_2d_context() : fp3d_input::context();
            while( is_open ) {
                ui_manager::redraw();
                if( !is_open && !result ) {
                    break;
                }
                if( pending_ability ) {
                    const ability_request request = std::move( *pending_ability );
                    pending_ability.reset();
                    execute_ability( request );
                    continue;
                }
                if( pending_recipe_favorite ) {
                    const auto request = *pending_recipe_favorite;
                    pending_recipe_favorite.reset();
                    action_message = fp3d_crafting::set_favorite( you, request.first, request.second ) ?
                                     std::string() : fp3d_ui::text( "This recipe is no longer available. Refresh the Crafting tab.", "配方已不在可用列表中，请刷新制作页。" );
                    recipes_loaded = false;
                    continue;
                }
                if( pending_travel ) {
                    const auto target = *pending_travel;
                    pending_travel.reset();
                    native_prompt_open = true;
                    const bool started = overmap_ui::try_travel_to_destination( you, target, target,
                                         fp3d_input::vehicle_controls() );
                    native_prompt_open = false;
                    if( started ) {
                        direct_action_completed = true;
                        is_open = false;
                        break;
                    }
                    // Cancelled/failed native confirmation leaves this same map panel open.
                    map_loaded = false;
                    continue;
                }
                if( pending_note ) {
                    std::string error;
                    if( fp3d_map::write_note( pending_note->first, pending_note->second, error ) ) {
                        note_status = pending_note->second.empty() ? fp3d_ui::text( "Marker deleted.", "标记已删除。" ) : fp3d_ui::text( "Marker saved.", "标记已保存。" );
                        note_draft = fp3d_map::marker_label( pending_note->second );
                        map_loaded = false;
                    } else {
                        note_status = std::move( error );
                    }
                    pending_note.reset();
                    continue;
                }
                if( result && ( result->kind == fp3d_inventory::operation_kind::place ||
                                result->kind == fp3d_inventory::operation_kind::drop ||
                                result->kind == fp3d_inventory::operation_kind::insert ||
                                result->kind == fp3d_inventory::operation_kind::pickup ||
                                result->kind == fp3d_inventory::operation_kind::wield ||
                                result->kind == fp3d_inventory::operation_kind::wear ||
                                result->kind == fp3d_inventory::operation_kind::takeoff ||
                                result->kind == fp3d_inventory::operation_kind::follower_order ||
                                result->kind == fp3d_inventory::operation_kind::craft ) ) {
                    std::string error;
                    if( fp3d_inventory::execute( *result, you, here, &error ) ) {
                        direct_action_completed = true;
                        if( result->kind == fp3d_inventory::operation_kind::craft ) {
                            recipes_loaded = false;
                        }
                        if( result->kind == fp3d_inventory::operation_kind::follower_order ) {
                            journal_loaded = false;
                        }
                        action_message = std::move( error );
                        selected.clear();
                        activity_pending = static_cast<bool>( you.activity ) || you.get_moves() <= 0;
                        if( activity_pending ) {
                            resume_after_activity = true;
                        }
                        refresh_items();
                    } else {
                        action_message = std::move( error );
                        if( result->kind == fp3d_inventory::operation_kind::craft ) {
                            recipes_loaded = false;
                        }
                        if( result->kind == fp3d_inventory::operation_kind::follower_order ) {
                            journal_loaded = false;
                        }
                    }
                    result.reset();
                    if( activity_pending ) { break; }
                    continue;
                }
                const auto &action = context.handle_input( 16 );
                const bool tab_pressed = context.get_raw_input().type == input_event_t::keyboard_code &&
                                         context.get_raw_input().get_first_input() == SDLK_TAB;
                if( action == "QUIT" || action == "FP3D_PANEL" ||
                    ( tab_pressed && !ImGui::GetIO().WantTextInput ) ||
                    ( !ImGui::GetIO().WantTextInput &&
                      profile.input_to_action( context.get_raw_input() ) == "FP3D_PANEL" ) ) {
                    if( details_open ) {
                        details_open = false;
                    } else if( !ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopupId ) ) {
                        is_open = false;
                    }
                }
            }
            if( direct_action_completed ) {
                fp3d_inventory::operation completed;
                completed.kind = fp3d_inventory::operation_kind::completed;
                return completed;
            }
            return std::move( result );
        }
};
std::unique_ptr<panel> retained_panel;
}
void clear_resume()
{
    resume_after_activity = false;
    retained_panel.reset();
}
int scale_percent()
{
    return 100 + scale_choice * 25;
}
bool transfer_pending()
{
    return retained_panel != nullptr;
}
bool take_resume()
{
    const bool resume = resume_after_activity;
    resume_after_activity = false;
    return resume;
}
std::unique_ptr<cataimgui::window> create( avatar &you, map &here, int scale_percent, bool nearby,
        int initial_page, item_location initial_use, std::optional<tripoint_abs_ms> pickup_target,
        std::optional<tripoint_abs_ms> crafting_position )
{
    if( scale_percent > 0 ) {
        scale_choice = std::clamp( ( scale_percent - 100 ) / 25, 0, 2 );
    }
    auto menu = std::make_unique<panel>( you, here, nearby, initial_page, initial_use, pickup_target );
    menu->set_crafting_position( crafting_position );
    return menu;
}
std::optional<fp3d_inventory::operation> show( avatar &you, map &here, bool nearby,
        int initial_page, std::optional<tripoint_abs_ms> pickup_target,
        std::optional<tripoint_abs_ms> crafting_position, bool thinking )
{
    fp3d_input::world_gestures().cancel();
    fp3d_compositor::set_input_context( "FP3D_PANEL" );
    ImGuiIO &imgui_io = ImGui::GetIO();
    const bool no_mouse = imgui_io.ConfigFlags & ImGuiConfigFlags_NoMouse;
    imgui_io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    auto menu = retained_panel ? std::move( retained_panel ) : std::make_unique<panel>( you, here, nearby, initial_page,
                item_location(), pickup_target );
    if( crafting_position ) {
        menu->set_crafting_position( crafting_position );
    }
    if( thinking ) {
        menu->show_thinking();
    }
    menu->resume();
    auto result = menu->run();
    const bool waiting = menu->waiting();
    if( waiting ) { retained_panel = std::move( menu ); }
    if( no_mouse ) {
        imgui_io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
    }
    if( !waiting ) { fp3d_compositor::set_input_context( "DEFAULTMODE" ); }
    return result;
}
}
#endif
