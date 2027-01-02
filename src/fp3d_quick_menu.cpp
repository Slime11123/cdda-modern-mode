#include "fp3d_ui_language.h"
#include "fp3d_quick_menu.h"

#include <string_view>
#include "fp3d_survival_style.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <cmath>
#include <map>
#include <vector>
#include <utility>
#include "cata_imgui.h"
#include "fp3d_wheel_label.h"
#include "cata_scope_helpers.h"
#include "fp3d_compositor.h"
#include "fp3d_input.h"
#include "fp3d_materials.h"
#include "fp3d_snapshot.h"
#include "fp3d_modern_ui.h"
#include "game.h"
#include "imgui/imgui.h"
#include "input_context.h"
#include "map.h"
#include "options.h"
#include "output.h"
#include "sdltiles.h"
#include "ui_manager.h"
#include "uilist.h"

namespace fp3d_quick_menu
{
namespace
{
constexpr float pi = 3.14159265358979323846f;

class wheel : public cataimgui::window
{
        float scale;
        float font_multiplier = 1.f;
        std::vector<entry> options;
        std::vector<uilist_entry> native_options;
        int page = 0;
        int slots_per_page;
        bool frame_input = false;
        std::string heading;
        int selected = -1;
        std::optional<int> chosen;
        std::map<std::string, SDL_Texture_Ptr> icons;
        unsigned icon_revision = 0;

        SDL_Texture *icon_for( const std::string &id ) {
            if( id.empty() ) {
                return nullptr;
            }
            const unsigned revision = fp3d_materials::revision();
            if( revision != icon_revision ) {
                icons.clear();
                icon_revision = revision;
            }
            const auto [it, added] = icons.try_emplace( id );
            if( added ) {
                fp3d_snapshot::sprite image;
                image.kind = fp3d_snapshot::sprite_kind::held_item;
                image.id = id;
                it->second = fp3d_materials::item_icon( image, false );
            }
            return it->second.get();
        }

        int page_size() const {
            return std::min( slots_per_page, static_cast<int>( options.size() ) - page * slots_per_page );
        }
        int pages() const {
            return std::max( 1, ( static_cast<int>( options.size() ) + slots_per_page - 1 ) / slots_per_page );
        }
        void change_page( int direction ) {
            page = ( page + direction + pages() ) % pages();
            selected = -1;
        }

        void choose( int index ) {
            if( index < 0 || index >= static_cast<int>( options.size() ) || !options[index].enabled ) {
                return;
            }
            if( native_options.empty() && options[index].action == ACTION_NULL && !options[index].command ) {
                is_open = false;
                return;
            }
            chosen = index;
            button_action = !native_options.empty() ? std::to_string( native_options[index].retval ) :
                            options[index].command ? options[index].command :
                            action_ident( options[index].action );
            is_open = false;
        }
        void move_selection( int direction ) {
            if( options.empty() ) {
                return;
            }
            const int count = page_size();
            int next = selected < 0 ? ( direction > 0 ? -1 : 0 ) : selected - page * slots_per_page;
            for( int step = 0; step < count; ++step ) {
                next = ( next + direction + count ) % count;
                if( options[page * slots_per_page + next].enabled ) {
                    selected = page * slots_per_page + next;
                    return;
                }
            }
        }
        cataimgui::bounds get_bounds() override {
            const auto size = ImGui::GetIO().DisplaySize;
            return { 0, 0, size.x, size.y };
        }
        void draw_controls() override {
            ImGui::SetWindowFontScale( font_multiplier );
            const auto size = ImGui::GetIO().DisplaySize;
            auto viewport = fp3d_compositor::viewport_pixels();
            if( viewport[2] <= 0 || viewport[3] <= 0 ) {
                viewport = { 0, 0, static_cast<int>( size.x ), static_cast<int>( size.y ) };
            }
            const ImVec2 center( viewport[0] + viewport[2] * .5f, viewport[1] + viewport[3] * .5f );
            const float font = ImGui::GetFontSize();
            const float radius_limit = std::min( viewport[2], viewport[3] ) * .38f;
            const float outer = std::min( radius_limit, frame_input ?
                                          std::min( font * 11.5f, std::max( font, viewport[3] * .5f - font * 3.1f ) ) :
                                          font * 11.5f );
            const float inner = outer * .36f;
            const auto mouse = ImGui::GetMousePos();
            if( pages() > 1 && ImGui::GetIO().MouseWheel != 0.0f ) {
                change_page( ImGui::GetIO().MouseWheel > 0.0f ? -1 : 1 );
            }
            const int sector = sector_at( mouse.x - center.x, mouse.y - center.y, inner, outer,
                                          page_size() );
            const int hovered = sector < 0 ? -1 : page * slots_per_page + sector;
            const auto delta = ImGui::GetIO().MouseDelta;
            if( delta.x != 0 || delta.y != 0 || selected < 0 ) {
                selected = hovered;
            }
            // Peer menus stay in the network loop instead of entering run().
            if( frame_input && !ImGui::GetIO().WantTextInput ) {
                if( ImGui::IsKeyPressed( ImGuiKey_Escape, false ) ) {
                    is_open = false;
                    return;
                }
                if( ImGui::IsKeyPressed( ImGuiKey_DownArrow ) ||
                    ImGui::IsKeyPressed( ImGuiKey_RightArrow ) ) {
                    move_selection( 1 );
                } else if( ImGui::IsKeyPressed( ImGuiKey_UpArrow ) ||
                           ImGui::IsKeyPressed( ImGuiKey_LeftArrow ) ) {
                    move_selection( -1 );
                } else if( ImGui::IsKeyPressed( ImGuiKey_PageUp ) ||
                           ImGui::IsKeyPressed( ImGuiKey_PageDown ) ) {
                    change_page( ImGui::IsKeyPressed( ImGuiKey_PageUp ) ? -1 : 1 );
                } else if( ImGui::IsKeyPressed( ImGuiKey_Enter, false ) ||
                           ImGui::IsKeyPressed( ImGuiKey_KeypadEnter, false ) ) {
                    choose( selected );
                    return;
                }
            }
            auto *draw = ImGui::GetWindowDrawList();
            const auto text = [&]( const char *value, float x, float y, ImU32 color ) {
                const auto extent = ImGui::CalcTextSize( value );
                if( frame_input && y > center.y + outer && extent.x > 0 ) {
                    // The guest HUD (including its hotbar) stays visible under the wheel.
                    const float fit = std::min( 1.0f, std::max( 1.0f, viewport[2] - font ) / extent.x );
                    const ImVec2 half( extent.x * fit / 2, extent.y * fit / 2 );
                    draw->AddRectFilled( ImVec2( x - half.x - font * .3f, y - half.y - font * .13f ),
                                         ImVec2( x + half.x + font * .3f, y + half.y + font * .13f ),
                                         IM_COL32( 8, 12, 16, 246 ) );
                    draw->AddText( ImGui::GetFont(), font * fit, ImVec2( x - half.x, y - half.y ), color, value );
                    return;
                }
                draw->AddText( ImVec2( x - extent.x / 2, y - extent.y / 2 ), color, value );
            };
            const ImU32 white = fp3d_survival_style::text;
            const ImU32 gold = fp3d_survival_style::accent;
            const float step = page_size() == 0 ? 0 : 2 * pi / page_size();
            for( int local = 0; local < page_size(); ++local ) {
                const int index = page * slots_per_page + local;
                const float angle = -pi / 2 + local * step;
                const float first = angle - step / 2 + .014f;
                const float last = angle + step / 2 - .014f;
                const auto path = [&]() {
                    draw->PathArcTo( center, outer, first, last, 16 );
                    draw->PathArcTo( center, inner, last, first, 8 );
                };
                const bool active = index == selected && options[index].enabled;
                path();
                draw->PathFillConcave( active ? fp3d_survival_style::selected :
                                       fp3d_survival_style::panel );
                path();
                draw->PathStroke( active ? gold : fp3d_survival_style::item,
                                  ImDrawFlags_Closed, active ? 2 : 1 );
                const float radius = ( inner + outer ) / 2;
                SDL_Texture *icon = icon_for( options[index].item_icon_id );
                const float icon_size = icon ? std::min( font * 1.9f, outer * .17f ) : 0.f;
                const float leading = icon_size * 1.1f;
                const float width = ( outer - inner ) * 1.05f;
                // Keep the icon and both lines inside narrow sectors. Preserve
                // the quantity when a long name needs an ellipsis.
                const float wrap = icon ? std::max( 1.f, std::min( width, radius * step * .9f ) - leading ) : width;
                const float label_font = icon ? std::min( font, wrap / 4.6f ) : font;
                ImVec2 extent;
                const std::string label = fit_wheel_label( options[index].label, icon != nullptr,
                [&]( const std::string &candidate ) {
                    extent = ImGui::GetFont()->CalcTextSizeA( label_font, FLT_MAX, wrap, candidate.c_str() );
                    return extent.y <= label_font * 2.1f;
                } );
                const float x = center.x + std::cos( angle ) * radius - ( leading + extent.x ) / 2;
                const float y = center.y + std::sin( angle ) * radius;
                if( icon ) {
                    draw->AddImage( reinterpret_cast<ImTextureID>( icon ),
                                    ImVec2( x, y - icon_size / 2 ), ImVec2( x + icon_size, y + icon_size / 2 ) );
                }
                draw->AddText( ImGui::GetFont(), label_font,
                               ImVec2( x + leading, y - extent.y / 2 ),
                               !options[index].enabled ? IM_COL32( 140, 140, 140, 255 ) : active ? gold : white,
                               label.c_str(), nullptr, wrap );
            }
            draw->AddCircleFilled( center, inner - 3, fp3d_survival_style::background, 48 );
            text( heading.c_str(), center.x, center.y - font * ( pages() > 1 ? 1.9f : .8f ), white );
            if( pages() > 1 ) {
                const std::string counter = std::to_string( page + 1 ) + " / " + std::to_string( pages() );
                text( counter.c_str(), center.x, center.y - font * .8f, white );
                const float width = inner * .88f;
                ImGui::SetCursorScreenPos( ImVec2( center.x - width - 2, center.y ) );
                if( ImGui::Button( fp3d_ui::text( "Previous Page", "上一页" ), ImVec2( width, font * 1.3f ) ) ) { change_page( -1 ); }
                ImGui::SetCursorScreenPos( ImVec2( center.x + 2, center.y ) );
                if( ImGui::Button( fp3d_ui::text( "Next Page", "下一页" ), ImVec2( width, font * 1.3f ) ) ) { change_page( 1 ); }
            }
            ImGui::SetCursorScreenPos( ImVec2( center.x - inner * .65f,
                                              center.y + font * ( pages() > 1 ? 1.5f : .3f ) ) );
            if( ImGui::Button( fp3d_ui::text( "Back", "返回" ), ImVec2( inner * 1.3f, font * 1.4f ) ) ) { is_open = false; }
            if( selected >= 0 ) {
                // Native labels can span two lines in the sector. Keep the footer on one line.
                if( native_options.empty() ) {
                    text( options[selected].description, center.x, center.y + outer + font, white );
                } else {
                    std::string hint = options[selected].label;
                    std::replace( hint.begin(), hint.end(), '\n', ' ' );
                    text( hint.c_str(), center.x, center.y + outer + font, white );
                }
            }
            text( pages() > 1 ? fp3d_ui::text( "Click to act / Scroll or PgUp and PgDn to change pages / Esc to close", "点击执行 / 滚轮或 PgUp、PgDn 翻页 / Esc 返回" ) :
                  fp3d_ui::text( "Click to act / Arrow keys to select / Enter to confirm / Esc to close", "点击执行 / 方向键选择 / Enter 确认 / Esc 返回" ), center.x, center.y + outer + font * 2.3f,
                  white );
            if( ImGui::IsMouseClicked( ImGuiMouseButton_Right ) ) {
                is_open = false;
            } else if( ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
                if( hovered >= 0 ) {
                    choose( hovered );
                } else if( std::hypot( mouse.x - center.x, mouse.y - center.y ) > inner ) {
                    is_open = false;
                }
            }
        }
    public:
        wheel( const std::vector<entry> &choices, const std::string &caption,
               int percent, int slots = 8 ) : cataimgui::window( fp3d_ui::text( "Quick Action Wheel", "快捷行动轮盘" ),
                           ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoBackground |
                           ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ),
            scale( std::clamp( percent, 100, 150 ) / 100.0f ),
            slots_per_page( std::clamp( slots, 8, realtime_slots ) ), heading( caption ) {
            use_default_theme = false;
            for( const auto &choice : choices ) {
                if( choice.visible ) {
                    options.push_back( choice );
                }
            }
        }
        wheel( const std::vector<uilist_entry> &choices, const std::string &caption,
               int percent, int initial_page ) : wheel( std::vector<entry>{}, caption, percent ) {
            options.clear();
            native_options = choices;
            for( const auto &choice : native_options ) {
                options.push_back( { choice.txt.c_str(), choice.desc.c_str(), ACTION_NULL, nullptr, choice.enabled } );
            }
            page = std::clamp( initial_page, 0, pages() - 1 );
        }
        std::optional<entry> choice() const {
            return chosen ? std::optional<entry>( options[*chosen] ) : std::nullopt;
        }
        std::optional<int> native_result() const {
            return chosen ? std::optional<int>( native_options[*chosen].retval ) : std::nullopt;
        }
        int current_page() const { return page; }
        void enable_frame_input() { frame_input = true; }
        void draw() override {
            if( !is_open ) {
                return;
            }
            auto *draw = ImGui::GetBackgroundDrawList();
            const auto size = ImGui::GetIO().DisplaySize;
            // The scene is already presented beneath this premultiplied UI layer.
            // A black scrim dims even pure-black pixels without changing exposure.
            draw->AddRectFilled( ImVec2( 0, 0 ), size, IM_COL32( 0, 0, 0, 82 ) );
            const fp3d_survival_style::scoped_theme theme( 1.f );
            ImFont *font = cataimgui::survival_font( std::lround( scale * 100 ) );
            font_multiplier = font ? 1.f : scale;
            if( font ) {
                ImGui::PushFont( font );
            }
            cataimgui::window::draw();
            if( font ) {
                ImGui::PopFont();
            }
        }
        std::optional<entry> run() {
            input_context context( "FP3D_WHEEL", keyboard_mode::keycode );
            for( const char *action : {
                     "QUIT", "CONFIRM", "UP", "DOWN", "LEFT", "RIGHT",
                     "SELECT", "MOUSE_MOVE", "ANY_INPUT", "PAGE_UP", "PAGE_DOWN"
                 } ) {
                context.register_action( action );
            }
            while( is_open && fp3d_compositor::survival_menu_available() ) {
                ui_manager::redraw();
                if( !is_open ) {
                    break;
                }
                const auto &action = context.handle_input( 16 );
                if( action == "QUIT" ) {
                    is_open = false;
                } else if( !fp3d_compositor::turn_based() &&
                           fp3d_input::modern_2d_context().input_to_action( context.get_raw_input() ) == "FP3D_ACTIONS" ) {
                    is_open = false;
                } else if( action == "DOWN" || action == "RIGHT" ) {
                    move_selection( 1 );
                } else if( action == "UP" || action == "LEFT" ) {
                    move_selection( -1 );
                } else if( action == "PAGE_UP" || action == "PAGE_DOWN" ) {
                    change_page( action == "PAGE_UP" ? -1 : 1 );
                } else if( action == "CONFIRM" && selected >= 0 ) {
                    choose( selected );
                }
            }
            return chosen ? std::optional<entry>( options[*chosen] ) : std::nullopt;
        }
};

class dropdown : public cataimgui::window
{
        std::vector<entry> options;
        point anchor;
        float scale;
        float font_multiplier = 1.f;
        int selected = 0;
        std::optional<int> chosen;
        bool first_frame = true;
        int money_limit = 0;
        int liter_price = 0;
        bool angle = false;
        bool quantity = false;
        std::string summary;
        int amount = 0;
        void choose( int index ) {
            if( index < 0 || index >= static_cast<int>( options.size() ) || !options[index].enabled ) {
                return;
            }
            if( angle || money_limit > 0 ) {
                if( angle ? amount < 0 || amount >= 360 : amount <= 0 || amount > money_limit ) {
                    return;
                }
                options[index].amount = amount;
            }
            chosen = index;
            button_action = options[index].command ? options[index].command : action_ident( options[index].action );
            is_open = false;
        }
        cataimgui::bounds get_bounds() override {
            const auto size = ImGui::GetIO().DisplaySize;
            float desired = ( summary.empty() ? 260 : 420 ) * scale;
            for( const auto &option : options ) {
                desired = std::max( desired, ImGui::CalcTextSize( option.label ).x * font_multiplier + 32 * scale );
            }
            const float width = std::min( { desired, 520 * scale, size.x } );
            const float wrap = std::max( 1.f, width - 40 * scale ) / font_multiplier;
            const float extra = summary.empty() ? 0.f :
                                ImGui::CalcTextSize( summary.c_str(), nullptr, false, wrap ).y * font_multiplier;
            const float height = std::min( ( ( angle || money_limit > 0 ? 200 : 96 ) +
                                             options.size() * 32 ) * scale + extra, size.y );
            return { std::clamp( static_cast<float>( anchor.x ), 0.0f, size.x - width ),
                     std::clamp( static_cast<float>( anchor.y ), 0.0f, size.y - height ), width, height };
        }
        void draw_controls() override {
            ImGui::SetWindowFontScale( font_multiplier );
            if( !summary.empty() ) {
                ImGui::TextWrapped( "%s", summary.c_str() );
                ImGui::Separator();
            }
            if( angle || money_limit > 0 ) {
                ImGui::TextWrapped( "%s", angle ? fp3d_ui::text( "Degrees clockwise from east (0–359)",
                                    "从正东顺时针旋转的角度（0–359）" ) :
                                    quantity ? fp3d_ui::text( "Quantity", "数量" ) :
                                    liter_price ? fp3d_ui::text( "Liters", "购买升数" ) :
                                    fp3d_ui::text( "Amount in cents", "金额（美分）" ) );
                ImGui::SetNextItemWidth( -1 );
                ImGui::InputInt( "##amount", &amount, 0, 0 );
                if( angle ) {
                    options.front().enabled = amount >= 0 && amount < 360;
                } else {
                    if( quantity ) {
                        ImGui::Text( "%d / %d", amount, money_limit );
                    } else if( liter_price ) {
                        ImGui::Text( "%d / %d L   %s", amount, money_limit,
                                     format_money( std::clamp( amount, 0, money_limit ) * liter_price ).c_str() );
                    } else {
                        ImGui::Text( "%s / %s", format_money( std::max( 0, amount ) ).c_str(),
                                     format_money( money_limit ).c_str() );
                    }
                    ImGui::SameLine();
                    if( ImGui::SmallButton( fp3d_ui::text( "All", "全部" ) ) ) {
                        amount = money_limit;
                    }
                    options.front().enabled = amount > 0 && amount <= money_limit;
                }
            }
            for( int index = 0; index < static_cast<int>( options.size() ); ++index ) {
                const auto &option = options[index];
                ImGui::PushID( index );
                ImGui::BeginDisabled( !option.enabled );
                if( ImGui::Selectable( option.label, selected == index, 0, ImVec2( 0, 28 * scale ) ) ) {
                    choose( index );
                }
                if( ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) ) {
                    selected = index;
                    // The aiming screen uses left release to move its cursor.
                    if( option.enabled && option.action != ACTION_FIRE &&
                        ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
                        choose( index );
                    }
                }
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            if( selected >= 0 && selected < static_cast<int>( options.size() ) ) {
                const auto &option = options[selected];
                ImGui::Separator();
                ImGui::PushTextWrapPos( 0 );
                ImGui::TextDisabled( "%s", option.description );
                ImGui::PopTextWrapPos();
            }
            // Ignore the right press that opened this list.
            const auto mouse = ImGui::GetMousePos();
            const auto pos = ImGui::GetWindowPos();
            const auto size = ImGui::GetWindowSize();
            const bool inside = mouse.x >= pos.x && mouse.y >= pos.y &&
                                mouse.x < pos.x + size.x && mouse.y < pos.y + size.y;
            if( !first_frame && ( ImGui::IsMouseClicked( ImGuiMouseButton_Right ) ||
                                  ( ImGui::IsMouseClicked( ImGuiMouseButton_Left ) &&
                                    !inside ) ) ) {
                is_open = false;
            }
            first_frame = false;
        }
    public:
        void set_available( std::string_view command, bool enabled, const char *description ) {
            for( auto &option : options ) {
                if( option.command && command == option.command ) {
                    option.enabled = enabled;
                    option.description = description;
                }
            }
        }
        dropdown( const std::vector<entry> &choices, const point &position, int percent,
                  int limit = 0, bool degrees = false, const std::string &caption = {},
                  int unit_price = 0, bool units = false ) :
            cataimgui::window( fp3d_ui::text( "Tile Actions", "地块操作" ), ImGuiWindowFlags_NoTitleBar ),
            anchor( position ),
            scale( std::clamp( percent, 100, 150 ) / 100.0f ), money_limit( limit ),
            liter_price( unit_price ), angle( degrees ), quantity( units ), summary( caption ),
            amount( units ? 1 : 0 ) {
            use_default_theme = false;
            for( const auto &option : choices ) {
                if( option.visible ) { options.push_back( option ); }
            }
        }
        void draw() override {
            if( !is_open ) { return; }
            const fp3d_survival_style::scoped_theme theme( 1.f );
            ImFont *font = cataimgui::survival_font( std::lround( scale * 100 ) );
            font_multiplier = font ? 1.f : scale;
            if( font ) {
                ImGui::PushFont( font );
            }
            cataimgui::window::draw();
            if( font ) {
                ImGui::PopFont();
            }
        }
        std::optional<entry> run() {
            input_context context( "MODERN_2D_CONTEXT", keyboard_mode::keycode );
            for( const char *action : { "QUIT", "CONFIRM", "UP", "DOWN", "SELECT", "MOUSE_MOVE", "ANY_INPUT" } ) {
                context.register_action( action );
            }
            while( is_open && fp3d_compositor::survival_menu_available() ) {
                ui_manager::redraw();
                if( !is_open ) { break; }
                const auto &action = context.handle_input( 16 );
                if( action == "QUIT" ) { is_open = false; }
                if( action == "CONFIRM" ) { choose( selected ); }
                if( action == "UP" || action == "DOWN" ) {
                    const int count = options.size();
                    const int step = action == "UP" ? -1 : 1;
                    for( int i = 0; i < count; ++i ) {
                        selected = ( selected + count + step ) % count;
                        if( options[selected].enabled ) { break; }
                    }
                }
            }
            return take_choice();
        }
        std::optional<entry> take_choice() {
            const auto choice = std::exchange( chosen, std::nullopt );
            return choice ? std::optional<entry>( options[*choice] ) : std::nullopt;
        }
};
}

std::array<entry, 8> entries()
{
    // Resolve labels when opening the wheel, after the active language is set.
    return {{
        { fp3d_ui::text( "Throw", "投掷" ), fp3d_ui::text( "Choose an item and target. Throwing uses the base game's rules.", "选择物品与目标，按原版规则投掷。" ), ACTION_THROW, nullptr },
        { fp3d_ui::text( "Grab and Drag", "拖拽" ), fp3d_ui::text( "Aim at adjacent furniture or a vehicle and press E to confirm.", "选择后将准星对准相邻家具或车辆，按 E 确认。" ), ACTION_GRAB, nullptr },
        { fp3d_ui::text( "Mutation Abilities", "变异能力" ), fp3d_ui::text( "Open the classic mutation abilities and special actions menu.", "打开原版变异能力与特殊行动。" ), ACTION_MUTATIONS, nullptr },
        { fp3d_ui::text( "Bionics", "仿生装置" ), fp3d_ui::text( "Open classic bionics controls.", "打开原版仿生装置控制。" ), ACTION_BIONICS, nullptr },
        { fp3d_ui::text( "Reload", "装填" ), fp3d_ui::text( "Reload the wielded weapon using the base game's ammunition and time costs.", "装填手持武器，沿用原版弹药与耗时。" ), ACTION_RELOAD_WIELDED, nullptr },
        { fp3d_ui::text( "Nearby Items", "附近物品" ), fp3d_ui::text( "Browse visible items and containers within reach.", "查看当前可见且可触及的物品与容器。" ), ACTION_NULL, "FP3D_PICKUP_LONG" },
        { fp3d_ui::text( "Survival Menu", "生存面板" ), fp3d_ui::text( "Equipment, inventory, health, crafting, and map.", "装备、背包、健康、制作与地图。" ), ACTION_NULL, "FP3D_PANEL" },
        { fp3d_ui::text( "More Actions", "更多行动" ), fp3d_ui::text( "Open the action wheel by category.", "打开分类行动轮盘。" ), ACTION_ACTIONMENU, nullptr }
    }};
}
std::vector<entry> entries( bool include_character_actions )
{
    const auto defaults = entries();
    std::vector<entry> result( defaults.begin(), defaults.end() );
    if( include_character_actions ) {
        result.push_back( { fp3d_ui::text( "Character Actions", "角色动作" ),
                            fp3d_ui::text( "Play a gesture with the 3D player model.", "播放玩家 3D 模型的动作。" ),
                            ACTION_NULL, "FP3D_CHARACTER_ACTIONS" } );
    }
    return result;
}

entry auto_attack_entry()
{
    const bool enabled = get_option<bool>( auto_attack_command );
    return { enabled ? fp3d_ui::text( "Auto attack\n [Enabled]", "自动攻击\n[已开启]" ) :
             fp3d_ui::text( "Auto attack\n [Disabled]", "自动攻击\n[已关闭]" ),
             enabled ? fp3d_ui::text( "Disable automatic melee attacks.", "点击关闭自动近战攻击。" ) :
             fp3d_ui::text( "Automatically melee the nearest visible hostile in reach.",
                            "点击开启，自动近战攻击范围内最近的可见敌对怪物。" ),
             ACTION_NULL, auto_attack_command };
}

const char *toggle_auto_attack()
{
    // This is the local F5 preference. The usual combat input carries it to the host.
    get_options().get_option( auto_attack_command ).setNext();
    get_options().save();
    return get_option<bool>( auto_attack_command ) ?
           fp3d_ui::text( "Auto attack enabled.", "自动攻击已开启。" ) :
           fp3d_ui::text( "Auto attack disabled.", "自动攻击已关闭。" );
}

std::vector<entry> realtime_entries( bool magiclysm )
{
    std::vector<entry> choices;
    choices.reserve( realtime_slots );
    for( const entry &option : entries() ) {
        if( option.action != ACTION_THROW ) {
            choices.push_back( option );
        }
    }
    choices.push_back( { fp3d_ui::text( "Held item", "手上物品" ),
                         fp3d_ui::text( "Quick wield, use, drop or stow an item.", "快速持握、使用、放下或收纳物品。" ),
                         ACTION_NULL, "FP3D_HELD_ITEM" } );
    choices.push_back( auto_attack_entry() );
    if( magiclysm ) {
        choices.push_back( { fp3d_ui::text( "Magiclysm", "大魔法" ),
                             fp3d_ui::text( "Open the shared Magiclysm spell page.",
                                            "打开共用的大魔法页面。" ),
                             ACTION_NULL, "FP3D_MAGIC_MENU" } );
    }
    return choices;
}

int sector_at( float x, float y, float inner_radius, float outer_radius, int count )
{
    if( !std::isfinite( x ) || !std::isfinite( y ) || inner_radius < 0 ||
        outer_radius <= inner_radius || count < 1 || count > realtime_slots ) {
        return -1;
    }
    const float radius = std::hypot( x, y );
    if( radius <= inner_radius || radius > outer_radius ) {
        return -1;
    }
    const float step = 2 * pi / count;
    float angle = std::atan2( y, x ) + pi / 2 + step / 2;
    if( angle < 0 ) {
        angle += 2 * pi;
    }
    return static_cast<int>( angle / step ) % count;
}
std::unique_ptr<cataimgui::window> create( int scale_percent )
{
    return std::make_unique<wheel>( entries( fp3d_compositor::character_actions_available() ),
                                    fp3d_ui::text( "Quick Actions", "快捷行动" ), scale_percent, 9 );
}
std::unique_ptr<cataimgui::window> create( const std::array<entry, 8> &choices,
        const std::string &heading, int scale_percent )
{
    return std::make_unique<wheel>( std::vector<entry>( choices.begin(), choices.end() ),
                                    heading, scale_percent );
}
std::optional<entry> show()
{
    while( true ) {
        auto options = entries( fp3d_compositor::character_actions_available() );
        if( fp3d_modern_ui::magiclysm_enabled() ) {
            options.push_back( { fp3d_ui::text( "Magiclysm", "大魔法" ),
                                 fp3d_ui::text( "Open the shared Magiclysm spell page.",
                                                "打开共用的大魔法页面。" ),
                                 ACTION_NULL, "FP3D_MAGIC_MENU" } );
        }
        const auto choice = show_context( options,
                                          fp3d_ui::text( "Quick Actions", "快捷行动" ), 9 );
        if( choice && choice->command && std::string_view( choice->command ) == "FP3D_CHARACTER_ACTIONS" ) {
            const auto gesture = show_context( {
                { fp3d_ui::text( "Nod", "点头" ), fp3d_ui::text( "Play once without advancing the turn.", "播放一次，不推进回合。" ),
                  ACTION_NULL, "FP3D_EMOTE_NOD" }
            }, fp3d_ui::text( "Character Actions", "角色动作" ) );
            if( gesture ) {
                return gesture;
            }
            continue;
        }
        if( !choice || choice->action != ACTION_ACTIONMENU || !fp3d_compositor::view_3d() ) {
            return choice;
        }
        const auto action = handle_action_menu( get_map() );
        if( action != ACTION_NULL ) {
            return entry{ fp3d_ui::text( "Action", "行动" ), "", action, nullptr };
        }
    }
}
std::optional<entry> show( const std::array<entry, 8> &choices, const std::string &heading )
{
    return show_context( std::vector<entry>( choices.begin(), choices.end() ), heading );
}

std::optional<entry> show_context( const std::vector<entry> &choices, const std::string &heading,
                                   int slots_per_page )
{
    const bool has_action = std::any_of( choices.begin(), choices.end(), []( const entry &choice ) {
        return choice.visible && choice.enabled && ( choice.action != ACTION_NULL || choice.command );
    } );
    if( !fp3d_compositor::survival_menu_available() || !has_action ) {
        return std::nullopt;
    }
    fp3d_input::world_gestures().cancel();
    fp3d_compositor::set_input_context( "FP3D_WHEEL" );
    auto &io = ImGui::GetIO();
    const bool no_mouse = io.ConfigFlags & ImGuiConfigFlags_NoMouse;
    io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    on_out_of_scope restore( [&]() {
        if( no_mouse ) {
            io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
        }
        fp3d_input::world_gestures().cancel();
        fp3d_compositor::set_input_context( "DEFAULTMODE" );
        if( g ) {
            g->invalidate_main_ui_adaptor();
        }
    } );
    wheel menu( choices, heading, fp3d_modern_ui::scale_percent(), slots_per_page );
    return menu.run();
}

std::unique_ptr<cataimgui::window> create_paged( const std::vector<uilist_entry> &choices,
        const std::string &heading, int scale_percent, int page )
{
    return std::make_unique<wheel>( choices, heading, scale_percent, page );
}

std::optional<int> show_paged( const std::vector<uilist_entry> &choices,
                             const std::string &heading, int &page )
{
    if( !fp3d_compositor::survival_menu_available() || choices.empty() ) { return std::nullopt; }
    fp3d_input::world_gestures().cancel();
    fp3d_compositor::set_input_context( "FP3D_WHEEL" );
    auto &io = ImGui::GetIO();
    const bool no_mouse = io.ConfigFlags & ImGuiConfigFlags_NoMouse;
    io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    on_out_of_scope restore( [&]() {
        if( no_mouse ) { io.ConfigFlags |= ImGuiConfigFlags_NoMouse; }
        fp3d_input::world_gestures().cancel();
        fp3d_compositor::set_input_context( "DEFAULTMODE" );
        if( g ) { g->invalidate_main_ui_adaptor(); }
    } );
    wheel menu( choices, heading, fp3d_modern_ui::scale_percent(), page );
    menu.run();
    page = menu.current_page();
    return menu.native_result();
}

entry assist_entry( bool stop )
{
    return { stop ? fp3d_ui::text( "Stop assisting", "停止协助" ) : fp3d_ui::text( "Assist", "协助" ),
             fp3d_ui::text( "Each nearby helper adds one worker. Move to stop.",
                            "每多一人，增加一倍基础工作速度。移动即可停止协助。" ),
             ACTION_NULL, "FP3D_ASSIST" };
}

std::unique_ptr<cataimgui::window> create_context( const std::vector<entry> &choices,
        const std::string &heading, int scale_percent, int slots_per_page )
{
    auto panel = std::make_unique<wheel>( choices, heading, scale_percent, slots_per_page );
    panel->enable_frame_input();
    return panel;
}

std::optional<entry> context_choice( cataimgui::window &menu )
{
    const auto *panel = dynamic_cast<const wheel *>( &menu );
    return panel ? panel->choice() : std::nullopt;
}

std::unique_ptr<cataimgui::window> create_dropdown( const std::vector<entry> &choices,
        const point &anchor, int scale_percent, const std::string &summary )
{
    return std::make_unique<dropdown>( choices, anchor, scale_percent, 0, false, summary );
}

std::unique_ptr<cataimgui::window> create_quantity_dropdown( const entry &confirm, int limit,
        const point &anchor, int scale_percent, const std::string &summary )
{
    return std::make_unique<dropdown>( std::vector<entry>{ confirm }, anchor, scale_percent, limit,
                                       false, summary, 0, true );
}

std::unique_ptr<cataimgui::window> create_angle_dropdown( const entry &confirm,
        const point &anchor, int scale_percent )
{
    return std::make_unique<dropdown>( std::vector<entry>{ confirm }, anchor, scale_percent, 0, true );
}

std::unique_ptr<cataimgui::window> create_fuel_dropdown( const entry &confirm, int limit,
        int price, const point &anchor, int scale_percent, const std::string &summary )
{
    return std::make_unique<dropdown>( std::vector<entry>{ confirm }, anchor, scale_percent, limit,
                                       false, summary, price );
}

std::unique_ptr<cataimgui::window> create_money_dropdown( const entry &confirm, int limit,
        const point &anchor, int scale_percent )
{
    return std::make_unique<dropdown>( std::vector<entry>{ confirm }, anchor, scale_percent, limit );
}

void set_dropdown_available( cataimgui::window &menu, const char *command, bool enabled,
                             const char *description )
{
    static_cast<dropdown &>( menu ).set_available( command, enabled, description );
}

std::optional<entry> take_dropdown_choice( cataimgui::window &menu )
{
    auto *panel = dynamic_cast<dropdown *>( &menu );
    return panel ? panel->take_choice() : std::nullopt;
}

std::optional<entry> show_dropdown( const std::vector<entry> &choices, const point &anchor )
{
    if( !fp3d_compositor::survival_menu_available() || choices.empty() ) { return std::nullopt; }
    fp3d_compositor::set_input_context( "MODERN_2D_CONTEXT" );
    auto &io = ImGui::GetIO();
    const bool no_mouse = io.ConfigFlags & ImGuiConfigFlags_NoMouse;
    io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    io.ClearInputMouse();
    io.AddMousePosEvent( anchor.x, anchor.y );
    on_out_of_scope restore( [&]() {
        if( no_mouse ) { io.ConfigFlags |= ImGuiConfigFlags_NoMouse; }
        fp3d_compositor::set_input_context( "DEFAULTMODE" );
        if( g ) { g->invalidate_main_ui_adaptor(); }
    } );
    dropdown menu( choices, anchor, fp3d_modern_ui::scale_percent() );
    return menu.run();
}
}
#endif
