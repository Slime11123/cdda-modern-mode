#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_vehicle_workbench.h"

#include <algorithm>
#include <cmath>
#include "catacharset.h"
#include "fp3d_materials.h"
#include "fp3d_simple_ui.h"
#include "fp3d_ui_language.h"
#include "fp3d_vehicle_renderer.h"
#include "veh_type.h"
#include "vehicle.h"

void vehicle_workbench::read_vehicle( const vehicle &car )
{
    parts.clear();
    for( int i = 0; i < car.part_count(); ++i ) {
        const vehicle_part &p = car.part( i );
        if( !p.removed && !p.is_fake && !p.hidden ) {
            parts.push_back( { i, p.mount.raw(), p.info().id.str(), p.variant, p.hp(),
                               p.is_broken(), p.open } );
        }
    }
}

static int health( const workbench_part &p )
{
    const int max_hp = std::max( 1, vpart_id( p.type )->durability );
    return p.broken ? 0 : std::clamp( static_cast<int>( 100.0 * p.hp / max_hp ), 0, 100 );
}

static ImVec4 condition_color( int percent )
{
    return percent >= 75 ? ImVec4( .62f, .83f, .51f, 1 ) :
           percent >= 35 ? ImVec4( .97f, .72f, .31f, 1 ) : ImVec4( .96f, .41f, .31f, 1 );
}

void vehicle_workbench::draw( float height, bool allow_empty,
                              const std::function<void( point, int )> &select,
                              const std::function<void( int )> &actions )
{
    using fp3d_ui::text;
    if( revision != fp3d_materials::revision() ) {
        icons.clear();
        revision = fp3d_materials::revision();
    }
    std::map<point, const workbench_part *> cells;
    std::map<std::string, std::vector<const workbench_part *>> groups;
    point lo = cursor;
    point hi = cursor;
    for( const auto &p : parts ) {
        const auto &info = vpart_id( p.type ).obj();
        auto &top = cells[p.mount];
        if( !top || info.z_order > vpart_id( top->type )->z_order ) {
            top = &p;
        }
        lo.x = std::min( lo.x, p.mount.x );
        lo.y = std::min( lo.y, p.mount.y );
        hi.x = std::max( hi.x, p.mount.x );
        hi.y = std::max( hi.y, p.mount.y );
        std::string group = text( "Other", "其他" );
        for( const auto &cat : vpart_category::all() ) {
            if( cat.get_id() != "_all" && cat.get_id() != "_filter" && info.has_category( cat.get_id() ) ) {
                group = cat.name();
                break;
            }
        }
        groups[group].push_back( &p );
    }
    bool popup = false;
    const auto pick = [&]( point mount, int id, bool from_map ) {
        cursor = mount;
        selected = id;
        reveal = from_map;
        select( mount, id );
        popup = ImGui::IsMouseClicked( ImGuiMouseButton_Right );
    };
    const float font = ImGui::GetFontSize();
    const ImU32 gold = ImGui::GetColorU32( ImVec4( .88f, .66f, .32f, 1 ) );
    const float left = ImGui::GetContentRegionAvail().x * .41f;
    ImGui::BeginChild( "##chassis", ImVec2( left, height ), true );
    const auto heading = text( "FRONT", "车头" );
    ImGui::SetCursorPosX( ( left - ImGui::CalcTextSize( heading ).x ) * .5f );
    fp3d_simple_ui::accent_text( heading );
    const auto area = ImGui::GetContentRegionAvail();
    const auto origin = ImGui::GetCursorScreenPos();
    auto *draw = ImGui::GetWindowDrawList();
    const int border = allow_empty ? 1 : 0;
    const int cols = hi.y - lo.y + 1 + 2 * border;
    const int rows = hi.x - lo.x + 1 + 2 * border;
    const float step = std::max( .1f, std::min( { area.x / cols, area.y / rows, font * 5 } ) );
    const float x0 = origin.x + ( area.x - cols * step ) / 2;
    const float y0 = origin.y + ( area.y - rows * step ) / 2;
    const auto pos = [&]( point m ) {
        return ImVec2( x0 + ( m.y - lo.y + border ) * step, y0 + ( hi.x - m.x + border ) * step );
    };
    const auto end = [&]( ImVec2 a ) { return ImVec2( a.x + step, a.y + step ); };
    ImGui::InvisibleButton( "##map", ImVec2( std::max( 1.f, area.x ), std::max( 1.f, area.y ) ) );
    if( allow_empty && step > 7 ) {
        const auto line = ImGui::GetColorU32( ImGuiCol_Border, .35f );
        for( int i = 0; i <= cols; ++i ) {
            draw->AddLine( { x0 + i * step, y0 }, { x0 + i * step, y0 + rows * step }, line );
        }
        for( int i = 0; i <= rows; ++i ) {
            draw->AddLine( { x0, y0 + i * step }, { x0 + cols * step, y0 + i * step }, line );
        }
    }
    for( const auto &[m, p] : cells ) {
        const auto a = pos( m );
        const auto b = end( a );
        draw->AddRectFilled( a, b, ImGui::GetColorU32( ImGuiCol_FrameBg ) );
        fp3d_vehicle::part_view art;
        art.id = p->type;
        art.variant = p->variant;
        art.open = p->open;
        art.broken = p->broken;
        auto [it, fresh] = icons.try_emplace( fp3d_materials::vehicle_key( art ) );
        if( fresh ) {
            it->second = fp3d_materials::vehicle_icon( art );
        }
        if( it->second ) {
            draw->AddImage( reinterpret_cast<ImTextureID>( it->second.get() ), a, b );
        } else {
            const auto &variants = vpart_id( p->type )->variants;
            const auto v = variants.find( p->variant );
            const auto label = v == variants.end() ? "?" :
                               utf32_to_utf8( v->second.get_symbol( 0_degrees, p->broken ) );
            const float size = std::min( step, font * 2 );
            draw->AddText( ImGui::GetFont(), size, { a.x + ( step - size ) / 2, a.y + ( step - size ) / 2 },
                           gold, label.c_str() );
        }
        if( health( *p ) < 75 ) {
            draw->AddLine( { a.x, b.y - 1 }, { b.x, b.y - 1 },
                           ImGui::GetColorU32( condition_color( health( *p ) ) ), 2 );
        }
    }
    if( ImGui::IsItemHovered() ) {
        const auto mouse = ImGui::GetMousePos();
        const int col = std::floor( ( mouse.x - x0 ) / step );
        const int row = std::floor( ( mouse.y - y0 ) / step );
        const point m( hi.x + border - row, lo.y - border + col );
        if( col >= 0 && col < cols && row >= 0 && row < rows && ( allow_empty || cells.count( m ) ) ) {
            draw->AddRectFilled( pos( m ), end( pos( m ) ), ImGui::GetColorU32( ImGuiCol_HeaderHovered, .6f ) );
            if( ImGui::IsMouseClicked( 0 ) || ImGui::IsMouseClicked( 1 ) ) {
                pick( m, -1, true );
            } else if( cells.count( m ) ) {
                ImGui::BeginTooltip();
                for( const auto &p : parts ) {
                    if( p.mount == m ) {
                        ImGui::TextColored( condition_color( health( p ) ), "%s  %d%%",
                                            vpart_id( p.type )->name().c_str(), health( p ) );
                    }
                }
                ImGui::EndTooltip();
            }
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild( "##components", ImVec2( 0, height ), true );
    const bool scroll = reveal;
    reveal = false;
    bool scrolled = false;
    for( auto &[group, list] : groups ) {
        fp3d_simple_ui::accent_text( group );
        ImGui::Separator();
        std::stable_sort( list.begin(), list.end(), []( const auto *a, const auto *b ) {
            return a->mount.x != b->mount.x ? a->mount.x > b->mount.x : a->mount.y < b->mount.y;
        } );
        const bool split = ImGui::GetContentRegionAvail().x >= font * 40 && list.size() > 1 &&
                           ImGui::BeginTable( group.c_str(), 2, ImGuiTableFlags_SizingStretchSame |
                                              ImGuiTableFlags_BordersInnerV );
        for( const auto *p : list ) {
            if( split ) {
                ImGui::TableNextColumn();
            }
            ImGui::PushID( p->index );
            const bool current = p->mount == cursor && ( selected < 0 || p->index == selected );
            const auto &info = vpart_id( p->type ).obj();
            const auto a = ImGui::GetCursorScreenPos();
            const float width = ImGui::GetContentRegionAvail().x;
            const int hp = health( *p );
            ImGui::Selectable( "##part", current, 0, ImVec2( 0, font * 1.3f ) );
            if( ImGui::IsItemHovered() ) {
                draw->AddRect( pos( p->mount ), end( pos( p->mount ) ), gold, 0, 0, 2 );
                if( ImGui::IsMouseClicked( 0 ) || ImGui::IsMouseClicked( 1 ) ) {
                    pick( p->mount, p->index, false );
                } else {
                    ImGui::SetTooltip( "%s  %d / %d", info.name().c_str(), p->hp, info.durability );
                }
            }
            if( current && scroll && !scrolled ) {
                ImGui::SetScrollHereY( .35f );
                scrolled = true;
            }
            const float bar = std::min( font * 5, width * .18f );
            const float bx = a.x + width - font * 3.2f - bar;
            auto *out = ImGui::GetWindowDrawList();
            const auto label = info.name() + "  (" + std::to_string( p->mount.x ) + ", " +
                               std::to_string( p->mount.y ) + ")";
            out->PushClipRect( a, { std::max( a.x, bx - 4 ), a.y + font * 1.3f }, true );
            out->AddText( a, ImGui::GetColorU32( ImGuiCol_Text ), label.c_str() );
            out->PopClipRect();
            const auto tint = ImGui::GetColorU32( condition_color( hp ) );
            out->AddRectFilled( { bx, a.y + font * .45f }, { bx + bar, a.y + font * .65f },
                                ImGui::GetColorU32( ImGuiCol_Border ) );
            out->AddRectFilled( { bx, a.y + font * .45f }, { bx + bar * hp / 100, a.y + font * .65f }, tint );
            out->AddText( { bx + bar + 5, a.y }, tint, ( std::to_string( hp ) + "%" ).c_str() );
            ImGui::PopID();
        }
        if( split ) {
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();
    draw->AddRect( pos( cursor ), end( pos( cursor ) ), gold, 0, 0, 3 );
    if( popup ) {
        ImGui::OpenPopup( "##work" );
    }
    if( ImGui::BeginPopup( "##work" ) ) {
        ImGui::TextDisabled( "(%d, %d)", cursor.x, cursor.y );
        for( const auto &p : parts ) {
            if( p.mount == cursor && ( selected < 0 || p.index == selected ) ) {
                ImGui::PushID( p.index );
                const std::string label = vpart_id( p.type )->name() + "  " +
                                          std::to_string( health( p ) ) + "%";
                if( selected < 0 ) {
                    if( ImGui::BeginMenu( label.c_str() ) ) {
                        actions( p.index );
                        ImGui::EndMenu();
                    }
                } else {
                    ImGui::TextColored( condition_color( health( p ) ), "%s", label.c_str() );
                    actions( p.index );
                }
                ImGui::PopID();
            }
        }
        if( cells.count( cursor ) ) {
            ImGui::Separator();
        }
        actions( -1 );
        ImGui::EndPopup();
    }
}
#endif
