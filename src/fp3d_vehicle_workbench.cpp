#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_vehicle_workbench.h"

#include <algorithm>
#include <cmath>
#include "catacharset.h"
#include "fp3d_materials.h"
#include "fp3d_simple_ui.h"
#include "fp3d_ui_language.h"
#include "fp3d_vehicle_renderer.h"
#include "cata_imgui.h"
#include "flag.h"
#include "fp3d_row_text.h"
#include "itype.h"
#include "npc.h"
#include "output.h"
#include "units_utility.h"
#include "veh_interact.h"
#include "veh_type.h"
#include "vehicle.h"

static std::string part_detail( const vehicle_part &p )
{
    using fp3d_ui::text;
    const auto ammo = p.ammo_current();
    const auto tint = ammo.is_null() ? c_light_gray : item::find_type( ammo )->color;
    const bool leaking = p.is_leaking();
    const auto quantity = [&]( const std::string &value ) {
        const std::string star = leaking ? leak_marker : "";
        return star + colorize( value, tint ) + star;
    };
    std::string result;
    if( leaking ) {
        result = colorize( text( "Leaking", "泄漏" ), c_red ) + "  ";
    }
    if( !p.faults().empty() ) {
        result += colorize( text( "Fault", "故障" ), c_red ) + "  ";
    }
    if( p.is_engine() ) {
        if( !p.fuel_current().is_null() ) {
            result += colorize( item::nname( p.fuel_current() ), tint ) + "  ";
        }
        result += text( "Use ", "使用 " );
        result += p.enabled ? _( "Yes" ) : _( "No" );
    } else if( p.is_battery() ) {
        static const ammotype battery( "battery" );
        const int capacity = p.ammo_capacity( battery );
        result += colorize( string_format( "%d / %d  ", p.ammo_remaining(), capacity ), tint );
        result += quantity( capacity > 0 ? string_format( "%d%%", static_cast<int>(
                                100.0 * p.ammo_remaining() / capacity ) ) : "--" );
    } else if( p.is_reactor() || p.is_turret() ) {
        result += ammo.is_null() ? text( "Empty", "空" ) :
                  colorize( item::nname( ammo ), tint ) + "  " + quantity( std::to_string( p.ammo_remaining() ) );
    } else if( p.is_tank() || p.is_fuel_store() ) {
        if( ammo.is_null() ) {
            result += text( "Empty", "空" );
        } else {
            std::string name = item::nname( ammo );
            double liters;
            if( p.is_tank() ) {
                const item &liquid = p.get_base().legacy_front();
                if( liquid.has_own_flag( flag_FROZEN ) ) {
                    name += _( " (frozen)" );
                } else if( liquid.rotten() ) {
                    name += _( " (rotten)" );
                }
                liters = units::to_liter( liquid.volume() );
            } else {
                liters = units::to_liter( p.ammo_remaining() * 250_ml /
                                          std::max( 1, item::find_type( ammo )->stack_size ) );
            }
            result += colorize( name, tint ) + "  " + quantity( string_format( "%.1fL", round_up( liters, 1 ) ) );
        }
    } else if( p.is_seat() ) {
        if( const npc *who = p.crew() ) {
            result += colorize( who->get_name(), p.passenger_id == who->getID() ? c_green : c_light_gray );
        }
    }
    return result;
}

void vehicle_workbench::read_vehicle( map &here, const vehicle &car )
{
    parts.clear();
    summary.clear();
    int leaks = 0;
    bool engines = false;
    bool batteries = false;
    bool reactors = false;
    for( int i = 0; i < car.part_count(); ++i ) {
        const vehicle_part &p = car.part( i );
        if( !p.removed && !p.is_fake && !p.hidden ) {
            parts.push_back( { i, p.mount.raw(), p.info().id.str(), p.variant, p.hp(),
                               p.is_broken(), p.open } );
            parts.back().label = p.name();
            parts.back().detail = part_detail( p );
            parts.back().leaking = p.is_leaking();
            leaks += parts.back().leaking;
            engines |= p.is_engine();
            batteries |= p.is_battery();
            reactors |= p.is_reactor();
        }
    }
    if( engines ) {
        summary = string_format( _( "Engines: %sSafe %4d kW</color> %sMax %4d kW</color>" ),
                                 "<color_light_green>", units::to_kilowatt( car.total_power( here, true, true ) ),
                                 "<color_light_red>", units::to_kilowatt( car.total_power( here ) ) );
    }
    if( leaks ) {
        summary = colorize( string_format( fp3d_ui::text( "Leaks %d", "泄漏 %d 处" ), leaks ), c_red ) +
                  "    " + summary;
    }
    const auto power = [&]( const std::string &label, units::power rate ) {
        if( !summary.empty() ) {
            summary += "    ";
        }
        const int watts = units::to_watt( rate );
        summary += label + " " + colorize( std::abs( watts ) < 10000 ? string_format( "%+d W", watts ) :
                                           string_format( "%+.1f kW", watts / 1000.0 ),
                                           watts >= 0 ? c_light_green : c_light_red );
    };
    if( batteries ) {
        power( fp3d_ui::text( "Batteries", "电池" ), car.net_battery_charge_rate( here, true ) );
    }
    if( reactors ) {
        power( fp3d_ui::text( "Reactor max", "反应堆上限" ), car.max_reactor_epower() );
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
        // Keep leaking parts together at the top, regardless of language or category.
        groups[p.leaking ? std::string() : group].push_back( &p );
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
    if( !summary.empty() ) {
        const float before = ImGui::GetCursorPosY();
        cataimgui::draw_colored_text( summary, c_light_gray, ImGui::GetContentRegionAvail().x );
        height = std::max( font * 3, height - ( ImGui::GetCursorPosY() - before ) );
    }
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
    const auto warnings = groups.find( "" );
    if( warnings != groups.end() ) {
        const ImU32 red = ImGui::GetColorU32( fp3d_simple_ui::text_color( c_red ) );
        for( const auto *p : warnings->second ) {
            const auto a = pos( p->mount );
            const float radius = std::min( font * .38f, step * .2f );
            draw->AddCircleFilled( { a.x + step - radius, a.y + radius }, radius, red );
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
                        cataimgui::draw_colored_text( p.label.empty() ? vpart_id( p.type )->name() : p.label,
                                                     c_light_gray );
                        ImGui::SameLine();
                        ImGui::TextColored( condition_color( health( p ) ), "%d%%", health( p ) );
                        if( !p.detail.empty() ) {
                            cataimgui::draw_colored_text( p.detail, c_light_gray );
                        }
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
        if( group.empty() ) {
            ImGui::TextColored( fp3d_simple_ui::text_color( c_red ), "%s", text( "Leaking", "泄漏" ) );
        } else {
            fp3d_simple_ui::accent_text( group );
        }
        ImGui::Separator();
        std::stable_sort( list.begin(), list.end(), []( const auto *a, const auto *b ) {
            return a->mount.x != b->mount.x ? a->mount.x > b->mount.x : a->mount.y < b->mount.y;
        } );
        const bool split = ImGui::GetContentRegionAvail().x >= font * 40 && list.size() > 1 &&
                           ImGui::BeginTable( group.empty() ? "##leaks" : group.c_str(), 2, ImGuiTableFlags_SizingStretchSame |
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
            const std::string name = p->label.empty() ? info.name() : p->label;
            const float row_height = font * ( p->detail.empty() ? 1.3f : 2.55f );
            ImGui::Selectable( "##part", current, 0, ImVec2( 0, row_height ) );
            if( ImGui::IsItemHovered() ) {
                draw->AddRect( pos( p->mount ), end( pos( p->mount ) ), gold, 0, 0, 2 );
                if( ImGui::IsMouseClicked( 0 ) || ImGui::IsMouseClicked( 1 ) ) {
                    pick( p->mount, p->index, false );
                } else {
                    ImGui::BeginTooltip();
                    cataimgui::draw_colored_text( name, c_light_gray );
                    if( !p->detail.empty() ) {
                        cataimgui::draw_colored_text( p->detail, c_light_gray );
                    }
                    ImGui::Text( "%d / %d", p->hp, info.durability );
                    ImGui::EndTooltip();
                }
            }
            if( current && scroll && !scrolled ) {
                ImGui::SetScrollHereY( .35f );
                scrolled = true;
            }
            const float bar = std::min( font * 5, width * .18f );
            const float bx = a.x + width - font * 3.2f - bar;
            auto *out = ImGui::GetWindowDrawList();
            const auto label = name + "  (" + std::to_string( p->mount.x ) + ", " +
                               std::to_string( p->mount.y ) + ")";
            out->PushClipRect( a, { std::max( a.x, bx - 4 ), a.y + font * 1.3f }, true );
            fp3d_menu::draw_row_text( label, c_light_gray, a, bx - a.x - 4, false );
            out->PopClipRect();
            if( !p->detail.empty() ) {
                out->PushClipRect( a, { a.x + width, a.y + row_height }, true );
                fp3d_menu::draw_row_text( p->detail, c_light_gray, { a.x, a.y + font * 1.25f }, width, false );
                out->PopClipRect();
            }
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
