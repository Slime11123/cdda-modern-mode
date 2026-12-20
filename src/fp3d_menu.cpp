#include "fp3d_menu.h"
#include "fp3d_row_text.h"
#include "fp3d_nearby.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <map>
#include <utility>

#include "cata_imgui.h"
#include "cata_scope_helpers.h"
#include "cursesport.h"
#include "fp3d_materials.h"
#include "fp3d_survival_zoom.h"
#include "options.h"
#include "fp3d_simple_ui.h"
#include "fp3d_ui_language.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "output.h"
#include "realtime_modal_input.h"
#include "sdltiles.h"
#include "ui_manager.h"

namespace fp3d_menu
{
namespace
{
using fp3d_ui::text;

struct binding {
    input_context *context;
    std::vector<pane> panes;
    int column = -1;
    int index = -1;
};
thread_local binding *bound = nullptr;

struct heading {
    const char *id;
    const char *english;
    const char *chinese;
};
constexpr heading pages[] = {
    { "ADVANCED_INVENTORY", "Transfer items", "物品调度" },
    { "SORT_ARMOR", "Clothing layers", "穿戴层次" },
    { "ZONES_MANAGER", "Zones", "区域管理" },
    { "LIST_ITEMS", "Visible items", "视野内物品" },
    { "LIST_MONSTERS", "Visible creatures", "视野内生物" },
    { "VENDING_MACHINE", "Vending machine", "自动售货机" },
    { "SMART_ENGINE_CONTROLLER", "Engine controller", "智能发动机" },
    { "BODYGRAPH", "Body coverage", "身体防护" },
    { "CONSTRUCTION", "Construction", "建造蓝图" },
    { "AUTO_PICKUP", "Pickup rules", "自动拾取规则" },
    { "AUTO_PICKUP_TEST", "Matching items", "拾取匹配测试" },
    { "SAFEMODE", "Safe mode", "安全模式规则" },
    { "SAFEMODE_TEST", "Rule test", "安全规则测试" },
    { "AUTO_NOTES", "Map notes", "自动地图标记" },
    { "DISTRACTION_MANAGER", "Interruptions", "活动打断" },
    { "FACTION_MANAGER", "Factions & camp", "阵营与营地" },
    { "FACTIONS", "Assignments", "同伴任务" },
    { "PROFICIENCY_WINDOW", "Proficiencies", "熟练度" },
    { "BLOOD_TEST_RESULTS", "Blood analysis", "血液分析结果" },
    { "DIARY", "Diary", "日记" },
    { "PANEL_MGMT", "Sidebar layout", "侧栏布局" },
    { "COLORS", "Colors", "颜色管理" },
    { "STRING_EDITOR", "Edit", "编辑文本" },
    { "STRING_INPUT", "Input", "文本输入" },
    { "YESNOQUIT", "Terminal", "终端" },
    { "TERMINAL_CONTINUE", "Terminal", "终端" },
    { "VEH_SHAPES", "Part shape", "部件外形" },
    { "VEH_INTERACT", "Vehicle", "车辆" },
    { "CRAFTING", "Recipes", "制作" },
    { "OVERMAP", "World map", "大地图" },
    { "OVERMAP_EDITOR", "Map editor", "地图编辑" },
    { "LOOK", "Inspect", "观察" },
    { "PLAYER_INFO", "Character", "人物详情" },
    { "SCROLLABLE_TEXT", "Read", "阅读" },
    { "DISPLAY_HELP", "Help", "帮助" },
    { "OPTIONS", "Options", "游戏设置" },
    { "MODMANAGER_DIALOG", "Mods", "模组" },
    { "MODERN_DIRECTION", "Direction", "方向" },
    { "MODERN_ITEM_INFO", "Details", "物品说明" }
};

const char *caption( const std::string &id )
{
    static constexpr heading labels[] = {
        { "CONFIRM", "Confirm", "确认" }, { "QUIT", "Back", "返回" },
        { "TEXT.CONFIRM", "Done", "完成" }, { "TEXT.QUIT", "Cancel", "取消" },
        { "TEXT.CLEAR", "Clear", "清空" }, { "YES", "Yes", "是" }, { "NO", "No", "否" },
        { "UP", "Up", "上移" }, { "DOWN", "Down", "下移" },
        { "LEFT", "Left", "向左" }, { "RIGHT", "Right", "向右" },
        { "PREV_TAB", "Previous tab", "上一页签" }, { "NEXT_TAB", "Next tab", "下一页签" },
        { "PAGE_UP", "Page up", "上一页" }, { "PAGE_DOWN", "Page down", "下一页" },
        { "MOVE_SINGLE_ITEM", "Move one", "移动单件" },
        { "MOVE_VARIABLE_ITEM", "Quantity…", "指定数量" },
        { "MOVE_ITEM_STACK", "Move stack", "移动整组" },
        { "MOVE_ALL_ITEMS", "Move all", "全部移动" },
        { "ITEMS_INVENTORY", "Inventory", "背包" }, { "ITEMS_WORN", "Worn", "穿戴" },
        { "ITEMS_AROUND", "Nearby", "周围" }, { "TOGGLE_VEH", "Cargo / Ground", "车厢 / 地面" },
        { "FILTER", "Filter", "筛选" }, { "RESET_FILTER", "Clear filter", "清除筛选" },
        { "SORT", "Sort", "排序" }, { "EXAMINE", "Inspect", "查看" },
        { "TOGGLE_CLOTH", "Visibility", "显示外观" }, { "SORT_ARMOR", "Sort layers", "衣层排序" },
        { "ASSIGN_INVLETS", "Hotkeys", "分配快捷键" }, { "EQUIP_ARMOR_HERE", "Wear here", "在此穿戴" },
        { "USAGE_HELP", "Help", "使用帮助" },
        { "MOVE_ARMOR", "Move layer", "移动衣层" }, { "CHANGE_SIDE", "Swap side", "换侧" },
        { "ADD_ZONE", "New zone", "新建区域" }, { "REMOVE_ZONE", "Remove zone", "删除区域" },
        { "ADD_RULE", "Add rule", "添加规则" }, { "REMOVE_RULE", "Remove rule", "删除规则" },
        { "TEST_RULE", "Test", "测试规则" }, { "DELETE PAGE", "Delete page", "删除本页" },
        { "TERMINAL_NEXT", "Continue", "继续" },
        { "HOME", "First", "首项" }, { "END", "Last", "末项" },
        { "SWAP_RULE_GLOBAL_CHAR", "Transfer rule", "转移规则" },
        { "EXAMINE_CONTENTS", "Contents", "容器内容" },
        { "UNLOAD_CONTAINER", "Unload", "清空容器" },
        { "TOGGLE_AUTO_PICKUP", "Auto pickup", "自动拾取" },
        { "TOGGLE_FAVORITE", "Favorite", "收藏" },
        { "CATEGORY_SELECTION", "By category", "按分类选" },
        { "ITEMS_DRAGGED_CONTAINER", "Dragged", "拖拽容器" },
        { "ITEMS_PARENT", "Parent", "上层容器" },
        { "ITEMS_CONTAINER", "Container", "容器" },
        { "ITEMS_DEFAULT", "Defaults", "默认位置" },
        { "SAVE_DEFAULT", "Save layout", "保存布局" },
        { "SCROLL_ITEM_INFO_UP", "Details up", "说明上翻" },
        { "SCROLL_ITEM_INFO_DOWN", "Details down", "说明下翻" },
        { "SWITCH_AUTO_PICKUP_OPTION", "Auto pickup", "拾取开关" },
        { "SWITCH_SAFEMODE_OPTION", "Safe mode", "安全开关" },
        { "SWITCH_AUTO_NOTE_OPTION", "Auto notes", "标记开关" }
    };
    for( const auto &l : labels ) {
        if( l.id == id ) {
            return text( l.english, l.chinese );
        }
    }
    return nullptr;
}

struct command {
    std::string id;
    std::string name;
};

bool matches( const std::string &s, std::initializer_list<const char *> list )
{
    return std::find( list.begin(), list.end(), s ) != list.end();
}

} // namespace

// Keep colored spans on one baseline. Text layout must not enlarge a clipped
// row or move the next item's hit box.
void draw_row_text( const std::string &value, const nc_color &base, ImVec2 pos, float space,
                    bool lift_dark )
{
    const float width = ImGui::CalcTextSize( remove_color_tags( value ).c_str() ).x;
    const float scale = std::clamp( space / std::max( 1.f, width ), .8f, 1.f );
    const float font_size = ImGui::GetFontSize() * scale;
    std::vector<nc_color> colors{ base };
    for( std::string part : split_by_color( replace_colors( value ) ) ) {
        if( !part.empty() && part.front() == '<' ) {
            const auto tag = get_color_from_tag( part, report_color_error::no );
            if( tag.type == color_tag_parse_result::open_color_tag ) {
                colors.push_back( tag.color );
            } else if( tag.type == color_tag_parse_result::close_color_tag && colors.size() > 1 ) {
                colors.pop_back();
            }
            if( tag.type != color_tag_parse_result::non_color_tag ) {
                part = rm_prefix( part );
            }
        }
        if( part.empty() ) {
            continue;
        }
        ImVec4 rgb = fp3d_simple_ui::text_color( colors.back() );
        // Raise dark inventory tones while retaining their original hue.
        const float lift = std::max( 0.f, ( lift_dark ? .57f : 0.f ) - ( rgb.x * .3f + rgb.y * .6f + rgb.z * .1f ) );
        rgb.x = std::min( 1.f, rgb.x + lift );
        rgb.y = std::min( 1.f, rgb.y + lift );
        rgb.z = std::min( 1.f, rgb.z + lift );
        ImGui::GetWindowDrawList()->AddText( ImGui::GetFont(), font_size, pos,
                                             ImGui::GetColorU32( rgb ), part.c_str() );
        pos.x += ImGui::CalcTextSize( part.c_str() ).x * scale;
    }
}

namespace
{
void draw_cells( const cata_cursesport::curseline &line, int skip, float pitch, ImVec2 pos )
{
    ImDrawList *draw = ImGui::GetWindowDrawList();
    const auto &cells = line.chars;
    const float h = ImGui::GetFontSize();
    for( int i = skip; i < static_cast<int>( cells.size() ); ) {
        const int start = i;
        const auto &cell = cells[i];
        std::string run;
        do {
            run += cells[i++].ch;
        } while( i < static_cast<int>( cells.size() ) && cells[i].FG == cell.FG &&
                 cells[i].BG == cell.BG && cells[i].ch != " " && cell.ch != " " );
        if( run.empty() || run == " " ) {
            continue;
        }
        const size_t color = cell.FG == 0 ? cell.BG : cell.FG;
        if( color >= windowsPalette.size() ) {
            continue;
        }
        const auto &rgb = windowsPalette[color];
        const float scale = std::min( 1.f, pitch * ( i - start ) /
                                     std::max( 1.f, ImGui::CalcTextSize( run.c_str() ).x ) );
        const ImVec2 xy( pos.x + pitch * ( start - skip ), pos.y + ( 1 - scale ) * h / 2 );
        draw->AddText( ImGui::GetFont(), h * scale, xy,
                       color ? IM_COL32( rgb.r, rgb.g, rgb.b, 255 ) : IM_COL32( 222, 170, 85, 255 ),
                       run.c_str() );
    }
}
} // namespace

bool bound_to( const input_context &ctxt )
{
    return bound && bound->context == &ctxt;
}

bool enabled()
{
    return fp3d_simple_ui::active();
}

std::string read( input_context &ctxt, std::vector<pane> panes )
{
    if( !enabled() ) {
        return ctxt.handle_input();
    }
    binding data{ &ctxt, std::move( panes ) };
    restore_on_out_of_scope restore( bound );
    bound = &data;
    std::string action = ctxt.handle_input();
    if( data.column >= 0 && action == "FP3D_MENU_ROW" && !realtime::modal_input_interrupted() ) {
        data.panes[data.column].select( data.index );
    }
    return action;
}

struct controls::state {
    std::string category;
    std::string title;
    binding *data = nullptr;
    std::vector<command> actions;
    std::vector<command> primary;
    std::vector<command> navigation;
    std::vector<command> locations;
    std::string request;
    std::unique_ptr<ui_adaptor> host;
    std::map<std::string, SDL_Texture_Ptr> icons;
    unsigned revision = 0;
    bool hovered = false;
    bool restore_mouse = false;
    ImRect bounds;
    bool full = false;

    void choose( int col, int index ) {
        if( request.empty() && data->panes[col].select ) {
            data->column = col;
            data->index = index;
            request = "FP3D_MENU_ROW";
        }
    }

    void draw_pane( int col ) {
        const pane &p = data->panes[col];
        ImGui::PushID( col );
        if( !p.title.empty() ) {
            if( category == "ADVANCED_INVENTORY" ) {
                if( ImGui::Button( remove_color_tags( p.title ).c_str(), ImVec2( -1, 0 ) ) ) {
                    choose( col, -1 );
                }
                if( !p.subtitle.empty() ) {
                    draw_row_text( p.subtitle, c_light_gray, ImGui::GetCursorScreenPos(),
                                   ImGui::GetContentRegionAvail().x );
                    ImGui::Dummy( ImVec2( 0, ImGui::GetFontSize() ) );
                }
            } else {
                cataimgui::draw_colored_text( p.title, c_yellow, ImGui::GetContentRegionAvail().x );
            }
            ImGui::Separator();
        }
        if( ImGui::BeginChild( "items", ImVec2( 0, 0 ), false,
                               p.win ? ImGuiWindowFlags_HorizontalScrollbar : 0 ) ) {
            const float h = ImGui::GetFontSize();
            const float width = ImGui::GetContentRegionAvail().x;
            if( p.edit ) {
                if( p.edit() ) {
                    request = "FP3D_MENU_EDIT";
                }
            } else if( p.win ) {
                const auto &w = *p.win.get<cata_cursesport::WINDOW>();
                const float pitch = std::clamp( ( width - 14 ) / std::max( 1, w.width - p.skip ),
                                               h * .36f, h * .61f );
                int limit = p.last < 0 ? w.height : std::min( p.last, w.height );
                const auto empty_line = []( const cata_cursesport::curseline &line ) {
                    return std::none_of( line.chars.begin(), line.chars.end(), []( const auto &cell ) {
                        return !cell.ch.empty() && cell.ch != " ";
                    } );
                };
                while( limit > p.first && empty_line( w.line[limit - 1] ) ) {
                    --limit;
                }
                const bool diagram = category == "BODYGRAPH" && col == 1;
                for( int i = p.first; i < limit; ++i ) {
                    const auto &line = w.line[i];
                    bool highlight = false;
                    bool nonempty = false;
                    for( const auto &cell : line.chars ) {
                        highlight |= cell.BG != 0 && cell.ch != " ";
                        nonempty |= !cell.ch.empty() && cell.ch != " ";
                    }
                    const ImVec2 pos = ImGui::GetCursorScreenPos();
                    ImGui::PushID( i );
                    const ImVec2 size( std::max( width, pitch * ( w.width - p.skip ) + 12 ),
                                       diagram ? h - ImGui::GetStyle().ItemSpacing.y : h + 6 );
                    if( p.select && nonempty ) {
                        if( ImGui::Selectable( "##row", highlight, 0, size ) ) {
                            choose( col, i );
                        }
                    } else {
                        ImGui::Dummy( size );
                    }
                    if( highlight && p.select ) {
                        const auto key = ImGui::GetID( "active" );
                        if( !ImGui::IsItemVisible() && ImGui::GetStateStorage()->GetInt( key ) != ImGui::GetFrameCount() - 1 ) {
                            ImGui::SetScrollHereY();
                        }
                        ImGui::GetStateStorage()->SetInt( key, ImGui::GetFrameCount() );
                    }
                    if( ImGui::IsItemVisible() && nonempty ) {
                        draw_cells( line, p.skip, pitch, ImVec2( pos.x + 6, pos.y + 3 ) );
                    }
                    ImGui::PopID();
                }
            } else {
                const float height = h * 2.25f + 8;
                ImGuiListClipper clip;
                clip.Begin( static_cast<int>( p.rows.size() ), height + ImGui::GetStyle().ItemSpacing.y );
                const auto selected = std::find_if( p.rows.begin(), p.rows.end(), []( const row &r ) {
                    return r.selected;
                } );
                const int current = selected == p.rows.end() ? -1 :
                                    static_cast<int>( selected - p.rows.begin() );
                const auto key = ImGui::GetID( "selection" );
                const bool changed = ImGui::GetStateStorage()->GetInt( key, -1 ) != current;
                ImGui::GetStateStorage()->SetInt( key, current );
                if( current >= 0 && changed ) {
                    clip.IncludeItemByIndex( current );
                }
                while( clip.Step() ) {
                    for( int i = clip.DisplayStart; i < clip.DisplayEnd; ++i ) {
                        const row &r = p.rows[i];
                        ImGui::PushID( i );
                        const ImVec2 start = ImGui::GetCursorScreenPos();
                        if( ImGui::Selectable( "##entry", r.selected, 0, ImVec2( width, height ) ) ) {
                            choose( col, r.index );
                        }
                        if( i == current && changed && !ImGui::IsItemVisible() ) {
                            ImGui::SetScrollHereY();
                        }
                        ImDrawList *draw = ImGui::GetWindowDrawList();
                        if( r.selected ) {
                            draw->AddRectFilled( start, ImVec2( start.x + 3, start.y + height ),
                                                 IM_COL32( 229, 174, 81, 255 ) );
                        }
                        if( ImGui::IsItemHovered( ImGuiHoveredFlags_DelayNormal ) ) {
                            ImGui::SetTooltip( "%s", remove_color_tags( r.label + "  " + r.detail ).c_str() );
                        }
                        float x = start.x + 9;
                        if( !r.icon.empty() ) {
                            const auto ins = icons.try_emplace( r.icon );
                            if( ins.second ) {
                                ins.first->second = fp3d_materials::tileset_icon( r.icon );
                            }
                            if( const auto image = ins.first->second.get() ) {
                                draw->AddImage( reinterpret_cast<ImTextureID>( image ), ImVec2( x, start.y + 3 ),
                                                ImVec2( x + height - 6, start.y + height - 3 ) );
                            }
                            x += height;
                        }
                        ImGui::PushClipRect( start, ImVec2( start.x + width, start.y + height ), true );
                        const float space = start.x + width - x - 4;
                        draw_row_text( r.label, c_white, ImVec2( x, start.y + 3 ), space );
                        draw_row_text( r.detail, c_light_gray, ImVec2( x, start.y + h + 6 ), space );
                        ImGui::PopClipRect();
                        ImGui::PopID();
                    }
                }
                if( p.rows.empty() ) {
                    ImGui::TextDisabled( "%s", text( "Empty", "暂无条目" ) );
                }
            }
        }
        ImGui::EndChild();
        ImGui::PopID();
    }
    void button( const command &cmd, float width, bool accent = false ) {
        ImGui::PushID( cmd.id.c_str() );
        if( accent ) {
            ImGui::PushStyleColor( ImGuiCol_Button, ImVec4( .47f, .32f, .13f, 1 ) );
        }
        const float height = ImGui::GetFrameHeight() + 4;
        const float label_width = ImGui::CalcTextSize( cmd.name.c_str() ).x;
        const float scale = std::clamp( ( width - 8 ) / std::max( 1.f, label_width ), .72f, 1.f );
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const bool pressed = ImGui::Button( "##command", ImVec2( width, height ) );
        const float font_size = ImGui::GetFontSize() * scale;
        ImGui::PushClipRect( pos, ImVec2( pos.x + width, pos.y + height ), true );
        ImGui::GetWindowDrawList()->AddText( ImGui::GetFont(), font_size,
            ImVec2( pos.x + std::max( 4.f, ( width - label_width * scale ) / 2 ),
                    pos.y + ( height - font_size ) / 2 ), ImGui::GetColorU32( ImGuiCol_Text ),
            cmd.name.c_str() );
        ImGui::PopClipRect();
        if( pressed ) {
            request = cmd.id;
        }
        if( ImGui::IsItemHovered() && label_width + 12 > width ) {
            ImGui::SetTooltip( "%s", cmd.name.c_str() );
        }
        if( accent ) {
            ImGui::PopStyleColor();
        }
        ImGui::PopID();
    }

    void direction_pad() {
        static constexpr const char *directions[] = {
            "LEFTUP", "UP", "RIGHTUP", "LEFT", "pause", "RIGHT", "LEFTDOWN", "DOWN", "RIGHTDOWN"
        };
        static constexpr const char *places[] = {
            "NW", "N", "NE", "W", "CE", "E", "SW", "S", "SE"
        };
        static constexpr const char *zh[] = {
            "西北", "北", "东北", "西", "脚下", "东", "西南", "南", "东南"
        };
        const float w = ( ImGui::GetContentRegionAvail().x - 16 ) / 3;
        for( int i = 0; i < 9; ++i ) {
            if( i % 3 ) {
                ImGui::SameLine();
            }
            const std::string id = category == "ADVANCED_INVENTORY" ?
                                   std::string( "ITEMS_" ) + places[i] : directions[i];
            button( { id, text( places[i], zh[i] ) }, w );
        }
    }

    void choices( const std::vector<command> &list ) {
        for( const command &cmd : list ) {
            ImGui::PushID( cmd.id.c_str() );
            if( ImGui::MenuItem( cmd.name.c_str() ) ) {
                request = cmd.id;
            }
            ImGui::PopID();
        }
    }

    void popup( const char *id, bool location ) {
        const auto screen = ImGui::GetMainViewport()->Size;
        const float width = std::min( screen.x * .92f, ImGui::GetFontSize() * ( location ? 15 : 17 ) );
        const auto edge = ImGui::GetItemRectMax();
        const float pad = ImGui::GetStyle().ItemSpacing.y;
        if( full ) {
            ImGui::SetNextWindowPos( ImVec2( std::max( width + pad, edge.x ), edge.y + pad ),
                                    ImGuiCond_Always, ImVec2( 1.f, 0.f ) );
        }
        ImGui::SetNextWindowBgAlpha( 1.f );
        ImGui::SetNextWindowSizeConstraints( ImVec2( width, 0 ), ImVec2( screen.x * .95f, screen.y * .78f ) );
        if( !ImGui::BeginPopup( id ) ) {
            return;
        }
        if( location || category == "MODERN_DIRECTION" ) {
            direction_pad();
            if( !request.empty() ) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::Separator();
        }
        if( location ) {
            choices( locations );
        } else {
            choices( actions );
            if( !navigation.empty() ) {
                if( actions.empty() ) {
                    choices( navigation );
                } else {
                    ImGui::Separator();
                    if( ImGui::BeginMenu( text( "Navigation", "导航与翻页" ) ) ) {
                        choices( navigation );
                        ImGui::EndMenu();
                    }
                }
            }
        }
        ImGui::EndPopup();
    }

    void toolbar( float available, float height ) {
        const bool inventory = category == "ADVANCED_INVENTORY";
        const bool more = !actions.empty() || !navigation.empty() || category == "MODERN_DIRECTION";
        const int count = static_cast<int>( primary.size() ) + inventory + more;
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        const float title_width = ImGui::CalcTextSize( title.c_str() ).x;
        const bool separate = full && available < title_width + gap + count * ( ImGui::GetFontSize() * 4 + gap );
        if( full || !more ) {
            ImGui::AlignTextToFramePadding();
            fp3d_simple_ui::accent_text( title );
        }
        if( !count ) {
            return;
        }
        const float space = separate || ( !full && more ) ? available : available - title_width - gap;
        const float width = std::min( ( space + gap ) / count - gap, ImGui::GetFontSize() *
                                      ( full ? 5.5f : 8.f ) );
        const float start = ImGui::GetStyle().WindowPadding.x + available + gap - count * ( width + gap );
        if( ( full || !more ) && !separate ) {
            ImGui::SameLine( start );
        } else {
            ImGui::SetCursorPosX( start );
        }
        int used = 0;
        const auto next = [&]() {
            if( used++ ) {
                ImGui::SameLine();
            }
        };
        for( const command &cmd : primary ) {
            if( !matches( cmd.id, { "QUIT", "TEXT.QUIT" } ) ) {
                next();
                button( cmd, width, used == 1 && matches( cmd.id, { "CONFIRM", "TEXT.CONFIRM",
                        "MOVE_SINGLE_ITEM", "MOVE_ARMOR", "ADD_RULE", "ADD_ZONE" } ) );
            }
        }
        if( inventory ) {
            next();
            if( ImGui::Button( text( "Location…", "位置…" ), ImVec2( width, height ) ) ) {
                ImGui::OpenPopup( "locations" );
            }
            popup( "locations", true );
        }
        if( more ) {
            next();
            const std::string label = full ? text( "More…", "更多…" ) : title + "…";
            if( ImGui::Button( label.c_str(), ImVec2( width, height ) ) ) {
                ImGui::OpenPopup( "actions" );
            }
            popup( "actions", false );
        }
        for( const command &cmd : primary ) {
            if( matches( cmd.id, { "QUIT", "TEXT.QUIT" } ) ) {
                next();
                button( cmd, width );
            }
        }
    }

    void paint() {
        const fp3d_simple_ui::scoped_theme theme;
        const auto size = ImGui::GetMainViewport()->Size;
        const float h = ImGui::GetFontSize();
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        const float bar = ImGui::GetFrameHeight() + 4;
        const std::string key = "##modern_" + category;
        hovered = false;
        if( revision != fp3d_materials::revision() ) {
            icons.clear();
            revision = fp3d_materials::revision();
        }
        const bool nearby = full && matches( category, { "LIST_ITEMS", "LIST_MONSTERS" } );
        const auto &target = fp3d_nearby::selection;
        const auto dock = fp3d_nearby::sidebar( size.x, h, target ? &*target : nullptr );
        if( nearby && target ) {
            fp3d_nearby::mark( *target, dock );
        }
        if( full && !nearby ) {
            ImGui::GetBackgroundDrawList()->AddRectFilled( ImVec2( 0, 0 ), size, IM_COL32( 12, 11, 10, 255 ) );
        }
        const float compact = ( primary.size() + 1 ) * ( h * 8 + gap ) + 28;
        const float w = full ? size.x * .98f : std::min( size.x * .95f, compact );
        if( nearby ) {
            ImGui::SetNextWindowPos( { dock.x, 0 } );
            ImGui::SetNextWindowSize( { dock.width, size.y } );
        } else {
            ImGui::SetNextWindowPos( ImVec2( size.x * .5f, full ? size.y * .5f : size.y - 8 ),
                                    full ? ImGuiCond_Always : ImGuiCond_FirstUseEver,
                                    ImVec2( .5f, full ? .5f : 1.f ) );
            ImGui::SetNextWindowSize( ImVec2( w, full ? size.y * .97f : bar + 24 ) );
        }
        ImGui::SetNextWindowBgAlpha( 1.f );
        const int flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoNavInputs |
                          ImGuiWindowFlags_NoSavedSettings | ( full ? ImGuiWindowFlags_NoMove : 0 );
        if( ImGui::Begin( key.c_str(), nullptr, flags ) ) {
            if( !ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopup ) ) {
                ImGui::BringWindowToDisplayFront( ImGui::GetCurrentWindow() );
            }
            bounds = ImGui::GetCurrentWindow()->Rect();
            const float aw = ImGui::GetContentRegionAvail().x;
            toolbar( aw, bar );
            if( full ) {
                ImGui::Separator();
                const int count = static_cast<int>( data->panes.size() );
                const float pw = nearby ? aw : ( aw + gap ) / count - gap;
                const float list_height = ImGui::GetContentRegionAvail().y * .58f;
                for( int i = 0; i < count; ++i ) {
                    if( i && !nearby ) {
                        ImGui::SameLine();
                    }
                    ImGui::PushID( i );
                    if( ImGui::BeginChild( "pane", ImVec2( pw, nearby && i == 0 ? list_height : 0 ), true ) ) {
                        draw_pane( i );
                    }
                    ImGui::EndChild();
                    ImGui::PopID();
                }
            }
            hovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows |
                                              ImGuiHoveredFlags_AllowWhenBlockedByActiveItem ) ||
                      ImGui::IsPopupOpen( "actions" ) || ImGui::IsPopupOpen( "locations" );
        }
        ImGui::End();
    }
};

thread_local controls::state *controls::active = nullptr;

controls::controls( input_context &ctxt, const std::string &category,
                    const std::vector<std::string> &actions ) : previous( active )
{
    active = nullptr;
    binding *data = bound_to( ctxt ) ? bound : nullptr;
    if( !data && ( category == "DEFAULTMODE" || category == "default" || category == "DEFAULT" ) ) {
        return;
    }
    const std::string &id_page = category == "DEFAULTMODE" ? "MODERN_DIRECTION" :
                                 category == "default" ? "MODERN_ITEM_INFO" :
                                 category == "DEFAULT" ? "MODMANAGER_DIALOG" : category;
    const auto page = std::find_if( std::begin( pages ), std::end( pages ),
    [&]( const heading &p ) {
        return id_page == p.id;
    } );
    if( page == std::end( pages ) || !enabled() ) {
        return;
    }
    if( !data && ( category == "VEH_INTERACT" || category == "YESNOQUIT" ||
                   category == "ADVANCED_INVENTORY" ||
                   ( category == "STRING_INPUT" && std::find( actions.begin(), actions.end(),
                           "TEXT.LEFT" ) == actions.end() ) ) ) {
        return;
    }
    current = std::make_unique<state>();
    auto &s = *current;
    s.data = data;
    s.category = page->id;
    s.title = text( page->english, page->chinese );
    s.full = data && !data->panes.empty();
    for( const auto &id : actions ) {
        if( matches( id, { "toggle_language_to_en", "ANY_INPUT", "MOUSE_MOVE", "COORDINATE",
                          "SELECT", "SEC_SELECT", "CLICK_AND_DRAG", "HELP_KEYBINDINGS",
                          "SCROLL_UP", "SCROLL_DOWN", "TEXT.INPUT_FROM_FILE", "TEXT.PASTE" } ) ||
            ( category == "ADVANCED_INVENTORY" && id.find( "ITEMS_" ) == 0 && id.size() <= 8 ) ) {
            continue;
        }
        if( s.category == "MODERN_DIRECTION" && !matches( id, { "LEVEL_UP", "LEVEL_DOWN", "QUIT" } ) ) {
            continue;
        }
        if( category == "SMART_ENGINE_CONTROLLER" &&
            matches( id, { "LEFTUP", "LEFTDOWN", "RIGHTUP", "RIGHTDOWN" } ) ) {
            continue;
        }
        const char *label = caption( id );
        command cmd{ id, label ? label : remove_color_tags( ctxt.get_action_name( id ) ) };
        if( cmd.name.empty() ) {
            cmd.name = id;
        }
        if( id == "CONFIRM" && category == "TERMINAL_CONTINUE" ) {
            cmd.name = text( "Continue", "继续" );
        }
        // Rows, checkboxes, sliders and scrollbars already implement these inputs.
        // Keep the native keyboard bindings, but don't mirror them as buttons.
        if( s.full && id != "QUIT" && ( category == "DISTRACTION_MANAGER" ||
                                       category == "SMART_ENGINE_CONTROLLER" ) ) {
            continue;
        }
        if( s.full && category == "VENDING_MACHINE" && id != "CONFIRM" && id != "QUIT" ) {
            continue;
        }
        if( id == "CONFIRM" && matches( category, { "AUTO_PICKUP", "SAFEMODE", "ZONES_MANAGER", "DIARY" } ) ) {
            cmd.name = text( "Edit", "编辑" );
        }
        if( id == "CONFIRM" && category == "VENDING_MACHINE" ) {
            cmd.name = text( "Buy", "购买" );
        }
        if( category == "ADVANCED_INVENTORY" &&
            ( id.rfind( "ITEMS_", 0 ) == 0 || id == "TOGGLE_VEH" ) ) {
            s.locations.push_back( cmd );
        } else if( matches( id, { "CONFIRM", "QUIT", "TEXT.CONFIRM", "TEXT.QUIT", "YES", "NO",
                                 "TERMINAL_NEXT" } ) ||
                   ( s.full && matches( id, { "ADD_RULE", "MOVE_SINGLE_ITEM", "ADD_ZONE",
                                               "MOVE_ARMOR", "NEW_PAGE", "TOGGLE_PANEL" } ) ) ) {
            s.primary.push_back( cmd );
        } else if( matches( id, { "UP", "DOWN", "LEFT", "RIGHT", "PAGE_UP", "PAGE_DOWN",
                                  "HOME", "END", "LEFTUP", "LEFTDOWN", "RIGHTUP", "RIGHTDOWN" } ) ) {
            if( category != "ADVANCED_INVENTORY" ) {
                s.navigation.push_back( cmd );
            }
        } else if( category != "ADVANCED_INVENTORY" || id != "TOGGLE_TAB" ) {
            s.actions.push_back( cmd );
        }
    }
    if( !ui_adaptor::has_imgui() ) {
        s.host = std::make_unique<ui_adaptor>();
        s.host->is_imgui = true;
        s.host->on_redraw( []( ui_adaptor & ) {} );
    }
    s.restore_mouse = ( ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NoMouse ) != 0;
    ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    active = &s;
}

controls::~controls()
{
    if( current && current->restore_mouse && ImGui::GetCurrentContext() ) {
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouse;
    }
    active = previous;
}

bool controls::visible() const
{
    return current != nullptr;
}

bool controls::pointer_busy() const
{
    return current && ( current->hovered || current->full ) &&
           ( ImGui::IsMouseDown( 0 ) || ImGui::IsMouseReleased( 0 ) || ImGui::IsAnyItemActive() );
}

void controls::draw()
{
    if( active && ( !active->host || active->host->is_on_top ) ) {
        ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
        ImFont *font = cataimgui::survival_font( get_option<int>( fp3d_survival_zoom::option ) );
        if( font ) {
            ImGui::PushFont( font );
        }
        active->paint();
        if( font ) {
            ImGui::PopFont();
        }
    }
}

bool controls::intercept( input_event &ev )
{
    if( ev.type != input_event_t::mouse ) {
        return false;
    }
    return current->full || current->hovered ||
           current->bounds.Contains( ImVec2( ev.mouse_pos.x, ev.mouse_pos.y ) );
}

std::string controls::take()
{
    return std::exchange( current->request, {} );
}
} // namespace fp3d_menu
#endif
