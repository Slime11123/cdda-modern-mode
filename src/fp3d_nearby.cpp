#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_nearby.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "avatar.h"
#include "cata_tiles.h"
#include "fp3d_compositor.h"
#include "fp3d_peer_scene.h"
#include "fp3d_simple_ui.h"
#include "fp3d_ui_language.h"
#include "game.h"
#include "imgui/imgui.h"
#include "map.h"
#include "sdltiles.h"

namespace fp3d_nearby
{
thread_local std::optional<location> selection;

location local_position( const tripoint_bub_ms &target, std::array<double, 2> fraction )
{
    const auto &you = get_avatar();
    location result{ ( target - you.pos_bub() ).raw(), std::nullopt };
    if( fp3d_compositor::view_3d() ) {
        const auto at = get_map().get_abs( target );
        if( const auto p = fp3d_compositor::project_world( at.x() + fraction[0],
                          at.y() + fraction[1], at.z(), .65f ) ) {
            result.pixel = point( p->first, p->second );
        }
    } else if( tilecontext && result.delta.z == you.view_offset.z() ) {
        const int w = tilecontext->get_tile_width();
        const int h = tilecontext->get_tile_height();
        result.pixel = tilecontext->player_to_screen( target.xy() ) +
                       point( w / 2, tilecontext->is_isometric() ? h - w / 4 : h / 2 );
        if( !tilecontext->is_isometric() ) {
            *result.pixel += point( std::lround( ( fraction[0] - .5 ) * w ),
                                    std::lround( ( fraction[1] - .5 ) * h ) );
        }
    }
    return result;
}

layout sidebar( float screen, float font, const location *target )
{
    const float width = std::clamp( font * 32.f, screen * .30f, screen * .43f );
    // Keep the target clear even with camera panning disabled.
    const bool left = target && target->pixel && target->pixel->x < screen &&
                      target->pixel->x > screen - width - font * 1.5f &&
                      target->pixel->x > screen * .5f;
    return { left ? 0.f : screen - width, width };
}

static std::string bearing( const tripoint &offset )
{
    using fp3d_ui::text;
    std::string label;
    const auto add = [&]( int n, const char *negative, const char *positive ) {
        if( n ) {
            if( !label.empty() ) {
                label += "  ";
            }
            label += n < 0 ? negative : positive;
            label += std::to_string( std::abs( n ) );
        }
    };
    add( offset.x, text( "W", "西" ), text( "E", "东" ) );
    add( offset.y, text( "N", "北" ), text( "S", "南" ) );
    add( offset.z, text( "Down ", "下" ), text( "Up ", "上" ) );
    return label.empty() ? text( "Here", "脚下" ) : label;
}

void mark( const location &target, layout dock )
{
    const auto size = ImGui::GetMainViewport()->Size;
    const float font = ImGui::GetFontSize();
    const float lo = dock.x == 0 ? dock.width : 0.f;
    const float hi = dock.x == 0 ? size.x : dock.x;
    const auto &p = target.pixel;
    const bool visible = p && p->x >= lo && p->x < hi && p->y >= 0 && p->y < size.y;
    auto *draw = ImGui::GetForegroundDrawList();
    const ImU32 gold = IM_COL32( 255, 209, 88, 255 );
    const float r = std::max( 10.f, font * .85f );
    draw->PushClipRect( { lo, 0 }, { hi, size.y }, true );
    if( visible ) {
        const ImVec2 center( p->x, p->y );
        draw->AddCircle( center, r, IM_COL32( 0, 0, 0, 210 ), 32, 5.f );
        draw->AddCircle( center, r, gold, 32, 2.f );
    }
    // World bearings still locate a target behind the first-person camera or on another floor.
    const auto label = bearing( target.delta );
    const float w = ImGui::CalcTextSize( label.c_str() ).x;
    const float x = std::clamp( visible ? p->x - w / 2 : ( lo + hi - w ) / 2,
                                lo + 6, std::max( lo + 6, hi - w - 6 ) );
    const float y = visible && p->y > r + font + 12 ? p->y - r - font - 8 :
                    visible ? p->y + r + 8 : font;
    draw->AddRectFilled( { x - 5, y - 3 }, { x + w + 5, y + font + 3 }, IM_COL32( 12, 11, 10, 220 ), 3 );
    draw->AddText( { x, y }, gold, label.c_str() );
    draw->PopClipRect();
}

live_list::live_list() : window( "##nearby_live", ImGuiWindowFlags_NoDecoration |
                                    ImGuiWindowFlags_NoNavInputs ) {}

void live_list::update( std::vector<entry> next )
{
    const auto previous = rows.empty() ? 0 : rows[index].id;
    std::sort( next.begin(), next.end(), []( const entry &a, const entry &b ) {
        const auto distance = []( const tripoint &d ) {
            return std::max( { std::abs( d.x ), std::abs( d.y ), std::abs( d.z ) } );
        };
        const int da = distance( a.position.delta );
        const int db = distance( b.position.delta );
        return da != db ? da < db : a.id < b.id;
    } );
    rows = std::move( next );
    const auto found = std::find_if( rows.begin(), rows.end(), [previous]( const entry &e ) {
        return e.id == previous;
    } );
    const int current = found == rows.end() ? 0 : static_cast<int>( found - rows.begin() );
    reveal |= index != current;
    index = current;
}

void live_list::draw()
{
    if( !is_open ) {
        return;
    }
    if( !rows.empty() ) {
        const int step = ImGui::IsKeyPressed( ImGuiKey_DownArrow ) -
                         ImGui::IsKeyPressed( ImGuiKey_UpArrow );
        const int count = static_cast<int>( rows.size() );
        index = ( index + step + count ) % count;
        reveal |= step != 0;
    }
    const fp3d_simple_ui::scoped_theme theme;
    const auto size = ImGui::GetMainViewport()->Size;
    const auto dock = sidebar( size.x, ImGui::GetFontSize(), rows.empty() ? nullptr : &rows[index].position );
    ImGui::SetNextWindowPos( { dock.x, 0 } );
    ImGui::SetNextWindowSize( { dock.width, size.y } );
    if( ImGui::Begin( id.c_str(), nullptr, window_flags ) ) {
        draw_controls();
    }
    ImGui::End();
    if( !rows.empty() && is_open ) {
        mark( rows[index].position, dock );
    }
}

void live_list::draw_controls()
{
    using fp3d_ui::text;
    if( ImGui::Button( text( "Close", "关闭" ) ) || ImGui::IsKeyPressed( ImGuiKey_Escape, false ) ) {
        is_open = false;
    }
    ImGui::SameLine();
    fp3d_simple_ui::accent_text( text( "Visible creatures", "视野内生物" ) );
    ImGui::Separator();
    if( rows.empty() ) {
        ImGui::TextDisabled( "%s", text( "No visible creatures", "视野内没有生物" ) );
        return;
    }
    ImGui::BeginChild( "list" );
    for( int i = 0; i < static_cast<int>( rows.size() ); ++i ) {
        const auto &row = rows[i];
        ImGui::PushID( i );
        const auto start = ImGui::GetCursorScreenPos();
        const float line = ImGui::GetTextLineHeightWithSpacing();
        if( ImGui::Selectable( "##creature", i == index, 0, { 0, line * 2 } ) ) {
            index = i;
        }
        if( reveal && i == index ) {
            ImGui::SetScrollHereY();
        }
        auto *draw = ImGui::GetWindowDrawList();
        draw->AddText( start, ImGui::GetColorU32( ImGuiCol_Text ), row.name.c_str() );
        std::string detail = bearing( row.position.delta );
        if( row.maximum > 0 ) {
            detail += "   HP " + std::to_string( row.hp ) + "/" + std::to_string( row.maximum );
        }
        draw->AddText( { start.x, start.y + line }, IM_COL32( 230, 184, 104, 255 ),
                       ( detail + "   " + row.attitude ).c_str() );
        ImGui::PopID();
    }
    ImGui::EndChild();
    reveal = false;
}
}
#endif
