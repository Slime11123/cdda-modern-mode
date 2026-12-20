#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_gun_bench.h"

#include <algorithm>
#include <cmath>
#include "fp3d_materials.h"
#include "damage.h"
#include "scoped_rng.h"
#include "units.h"
#include "fp3d_survival_style.h"
#include "fp3d_ui_language.h"
#include "item.h"
#include "itype.h"
#include "output.h"
#include "string_formatter.h"

namespace
{
namespace style = fp3d_survival_style;
using fp3d_ui::text;

// Order the callouts from stock to muzzle. Unknown mod locations remain accessible.
int position( const std::string &id )
{
    static const std::vector<std::string> order = {
        "stock", "stock mount", "stock accessory", "sling", "grip", "grip mount",
        "sights mount", "sights", "mechanism", "brass catcher", "magazine", "loading port",
        "bore", "rail mount", "rail", "underbarrel mount", "underbarrel", "barrel", "muzzle"
    };
    const auto it = std::find( order.begin(), order.end(), id );
    return it == order.end() ? 10 : std::distance( order.begin(), it );
}

void centered( ImVec2 center, float width, ImU32 color, const std::string &label )
{
    const float half = width * .5f;
    auto *draw = ImGui::GetWindowDrawList();
    const auto size = ImGui::CalcTextSize( label.c_str() );
    draw->PushClipRect( { center.x - half, center.y - size.y }, { center.x + half, center.y + size.y }, true );
    draw->AddText( { center.x - std::min( half, size.x * .5f ), center.y - size.y * .5f },
                   color, label.c_str() );
    draw->PopClipRect();
}
}

fp3d_gun_stats fp3d_gun_stats::capture( const item &gun, const Character &actor )
{
    const scoped_rng_restore preserve;
    fp3d_gun_stats result;
    result.valid = true;
    const double fraction = static_cast<double>( gun.damage() ) / std::max( 1, gun.max_damage() );
    result.condition = std::clamp( static_cast<int>( std::round( 100 * ( 1 - fraction ) ) ), 0, 100 );
    result.grams = units::to_gram( gun.weight() );
    result.rounds = gun.ammo_remaining();
    const auto *ammo = gun.ammo_data();
    if( ammo && ammo->ammo ) {
        result.ammo = ammo->get_id().str();
        result.capacity = gun.ammo_capacity( ammo->ammo->type );
    }
    result.sights = gun.sight_dispersion( actor ).first;
    result.dispersion = gun.gun_dispersion( true, false );
    if( !gun.ammo_required() || result.rounds > 0 ) {
        result.damage = gun.gun_damage().total_damage();
        result.range = gun.gun_range( &actor );
        result.recoil = gun.gun_recoil( actor );
        result.noise = gun.gun_noise().volume;
    } else {
        result.damage = result.range = result.recoil = result.noise = -1;
    }
    return result;
}

void fp3d_gun_bench::open()
{
    std::stable_sort( slots.begin(), slots.end(), []( const auto &a, const auto &b ) {
        return position( a.first ) < position( b.first );
    } );
    active = true;
    selected = -1;
    mount = -1;
    method = 0;
}

void fp3d_gun_bench::picture( const std::string &id, const std::string &variation,
                              ImVec2 center, float width, float height )
{
    auto [it, added] = images.try_emplace( std::make_pair( id, variation ) );
    if( added ) {
        it->second = fp3d_materials::bench_icon( id, variation );
    }
    const auto &pic = it->second;
    if( !pic.art ) {
        // Many tilesets have weapon art but no sprites for individual attachments.
        // Use a compact slot symbol so a missing icon cannot overlap a popup label.
        const itype_id kind( id );
        if( !kind.is_valid() || !kind->gunmod ) {
            centered( center, width, style::heading, name );
            return;
        }
        auto *draw = ImGui::GetWindowDrawList();
        const float unit = std::min( width / 3, height / 1.7f );
        const auto pt = [&]( float x, float y ) {
            return ImVec2( center.x + x * unit, center.y + y * unit );
        };
        const auto key = kind->gunmod->location.str();
        if( key.find( "mount" ) != std::string::npos ) {
            draw->AddRectFilled( pt( -1.2f, -.32f ), pt( 1.2f, .05f ), style::muted, 2 );
            for( int i = -2; i <= 2; ++i ) {
                draw->AddRectFilled( pt( i * .48f - .16f, -.48f ),
                                     pt( i * .48f + .16f, -.25f ), style::text, 1 );
            }
            for( float x : { -.78f, .78f } ) {
                draw->AddRectFilled( pt( x - .22f, 0 ), pt( x + .22f, .42f ), style::muted, 1 );
                draw->AddCircleFilled( pt( x, .22f ), .105f * unit, style::background );
            }
        } else if( key == "sights" || id.find( "sight" ) != std::string::npos ) {
            draw->AddCircle( center, unit * .64f, style::text, 24, std::max( 1.f, unit * .09f ) );
            draw->AddLine( pt( -.85f, 0 ), pt( .85f, 0 ), style::muted );
            draw->AddLine( pt( 0, -.8f ), pt( 0, .8f ), style::muted );
            draw->AddCircleFilled( center, unit * .13f, style::accent );
        } else {
            draw->AddRect( pt( -1, -.48f ), pt( 1, .48f ), style::muted, 3, 0, 2 );
            draw->AddCircleFilled( pt( -.55f, 0 ), .18f * unit, style::text );
            draw->AddCircleFilled( pt( .55f, 0 ), .18f * unit, style::text );
        }
        return;
    }
    const float w = std::max( .01f, pic.last.x - pic.first.x );
    const float h = std::max( .01f, pic.last.y - pic.first.y );
    const float scale = std::min( width / w, height / h ) * .5f;
    ImGui::GetWindowDrawList()->AddImage( reinterpret_cast<ImTextureID>( pic.art.get() ),
            { center.x - w * scale, center.y - h * scale },
            { center.x + w * scale, center.y + h * scale }, pic.first, pic.last );
}

bool fp3d_gun_bench::draw( bool busy )
{
    if( revision != fp3d_materials::revision() ) {
        images.clear();
        revision = fp3d_materials::revision();
    }
    const float f = ImGui::GetFontSize();
    const float line = ImGui::GetFrameHeightWithSpacing();
    const float width = ImGui::GetContentRegionAvail().x;
    const auto origin = ImGui::GetCursorScreenPos();
    if( ImGui::Button( "X", { line, line } ) ) {
        active = false;
        return false;
    }
    ImGui::SameLine();
    ImGui::TextColored( style::color( style::accent ), "%s", text( "GUN MODIFICATION", "枪械改造" ) );
    const int used = std::count_if( slots.begin(), slots.end(), []( const auto &s ) {
        return !s.second.empty();
    } );
    const auto count = string_format( text( "Installed  %d / %d", "已安装  %d / %d" ), used, slots.size() );
    if( width > 32 * f ) {
        centered( { origin.x + width / 2, origin.y + line / 2 }, width - 24 * f, style::text, name );
        ImGui::SameLine( ImGui::GetCursorPosX() + width - ImGui::CalcTextSize( count.c_str() ).x - f );
        ImGui::TextDisabled( "%s", count.c_str() );
    } else {
        ImGui::TextUnformatted( name.c_str() );
    }
    ImGui::Separator();
    const float height = std::max( 14 * f, ImGui::GetContentRegionAvail().y - 2.6f * line );
    const int per_row = std::max( 1, static_cast<int>( width / ( f * 6.1f ) ) );
    const int bands = std::max( 1, ( static_cast<int>( slots.size() ) + 2 * per_row - 1 ) / ( 2 * per_row ) );
    const float card_h = std::clamp( height * .185f, 3.3f * f, 5.6f * f );
    const float band = card_h + .7f * f;
    const float canvas_h = std::max( height - 2, 2 * bands * band + 7 * f );
    const float sidebar = std::min( 13.f * f, width * .31f );
    ImGui::BeginChild( "##gun_performance", { sidebar, height }, true );
    ImGui::TextColored( style::color( style::accent ), "%s", text( "PERFORMANCE", "枪械性能" ) );
    ImGui::Spacing();
    if( stats.valid ) {
        const auto row = []( const char *label, const std::string &value, ImU32 tint = style::text ) {
            ImGui::TextDisabled( "%s", label );
            const float x = ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize( value.c_str() ).x;
            if( x > ImGui::GetItemRectSize().x + ImGui::GetStyle().WindowPadding.x + 3 ) {
                ImGui::SameLine( x );
            }
            ImGui::TextColored( style::color( tint ), "%s", value.c_str() );
            ImGui::Spacing();
        };
        const auto number = []( int value ) {
            return value < 0 ? std::string( "—" ) : std::to_string( value );
        };
        const auto condition = stats.condition > 65 ? style::normal :
                               stats.condition > 30 ? style::warning : style::danger;
        row( text( "Condition", "耐久度" ), std::to_string( stats.condition ) + "%", condition );
        ImGui::PushStyleColor( ImGuiCol_PlotHistogram, condition );
        ImGui::ProgressBar( stats.condition / 100.f, { -1, .29f * f }, "" );
        ImGui::PopStyleColor();
        ImGui::Spacing();
        row( text( "Weight", "重量" ), string_format( "%.2f kg", stats.grams / 1000. ) );
        ImGui::Separator();
        ImGui::Spacing();
        row( text( "Damage", "伤害" ), number( stats.damage ), style::heading );
        row( text( "Range", "最大射程" ), stats.range < 0 ? "—" :
             string_format( text( "%d tiles", "%d 格" ), stats.range ) );
        row( text( "Dispersion", "散布" ), number( stats.dispersion ) );
        row( text( "Sight dispersion", "瞄具散布" ), number( stats.sights ) );
        row( text( "Recoil", "后坐力" ), number( stats.recoil ) );
        row( text( "Noise", "噪音" ), number( stats.noise ) );
        ImGui::Separator();
        ImGui::Spacing();
        row( text( "Ammo", "弹药" ), stats.capacity > 0 ?
             string_format( "%d / %d", stats.rounds, stats.capacity ) : number( stats.rounds ) );
        if( !stats.ammo.empty() ) {
            ImGui::TextWrapped( "%s", item::nname( itype_id( stats.ammo ) ).c_str() );
        } else if( stats.damage < 0 ) {
            ImGui::TextDisabled( "%s", text( "Unloaded", "未装填" ) );
        }
    } else {
        ImGui::TextDisabled( "%s", text( "Unavailable", "暂无数据" ) );
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild( "##gun_canvas", { 0, height }, false, ImGuiWindowFlags_NoBackground );
    auto *draw = ImGui::GetWindowDrawList();
    const auto a = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const float cx = a.x + w / 2;
    const float cy = a.y + canvas_h / 2;
    const float gun_h = canvas_h - 2 * bands * band;
    const float gun_w = std::min( w * .56f, gun_h * 1.85f );
    draw->AddRectFilled( a, { a.x + w, a.y + canvas_h }, style::background, 4 );
    const ImU32 grid = IM_COL32( 140, 158, 175, 15 );
    for( float x = cx; x < a.x + w; x += 2 * f ) {
        for( float side : { x, 2 * cx - x } ) {
            draw->AddLine( { side, a.y }, { side, a.y + canvas_h }, grid );
        }
    }
    for( float y = cy; y < a.y + canvas_h; y += 2 * f ) {
        for( float side : { y, 2 * cy - y } ) {
            draw->AddLine( { a.x, side }, { a.x + w, side }, grid );
        }
    }
    picture( type, variant, { cx, cy }, gun_w, gun_h * .78f );
    if( slots.empty() ) {
        centered( { cx, a.y + f * 2 }, w, style::muted,
                  text( "No attachment slots", "该枪械没有可用配件槽" ) );
    }
    const int n = slots.size();
    for( int i = 0; i < n; ++i ) {
        const auto &[key, installed] = slots[i];
        const bool bottom = i % 2;
        const int row = i / 2 / per_row;
        const int col = i / 2 % per_row;
        const int columns = std::min( per_row, ( n + 1 - bottom ) / 2 - row * per_row );
        const float t = ( col + .5f ) / columns - .5f;
        const float x = cx + w * t * .96f;
        const float side = bottom ? 1.f : -1.f;
        const float y = cy + side * ( gun_h / 2 + ( row + .5f ) * band -
                                      t * t * std::min( gun_h * .52f, 6 * f ) );
        const float card_w = std::min( 7.4f * f, w * .9f / columns );
        const ImVec2 p( x - card_w / 2, y - card_h / 2 );
        const ImVec2 q( x + card_w / 2, y + card_h / 2 );
        const bool available = installed.empty() && std::any_of( choices.begin(), choices.end(),
        [&]( const candidate &part ) { return part.mount == slots[i].first; } );
        const auto title = gunmod_location( key ).name();
        ImGui::PushID( i );
        ImGui::SetCursorScreenPos( p );
        if( ImGui::InvisibleButton( "##mount", { card_w, card_h } ) ) {
            ImGui::OpenPopup( "##items" );
        }
        const bool hover = ImGui::IsItemHovered() || ImGui::IsPopupOpen( "##items" );
        const bool chosen = mount == i && selected >= 0;
        const ImU32 tint = chosen || hover ? style::accent : !installed.empty() ? style::normal :
                           available ? style::heading : style::muted;
        const ImVec2 pin( cx + ( t + ( bottom ? .035f : -.035f ) ) * gun_w * .85f,
                          cy + side * gun_h * .09f );
        draw->AddLine( { x, y - side * card_h / 2 }, pin, hover || chosen ? tint :
                       ( tint & 0xffffff ) | IM_COL32( 0, 0, 0, 110 ), hover ? 2 : 1 );
        draw->AddCircleFilled( pin, f * .24f, style::background );
        draw->AddCircle( pin, f * .24f, tint, 12, 1.5f );
        draw->AddRectFilled( p, q, chosen ? style::selected : hover ? style::hover : style::panel, 4 );
        draw->AddRect( p, q, chosen || hover || available || !installed.empty() ? tint : style::container,
                       4, 0, chosen ? 2.f : 1.f );
        centered( { x, p.y + f * .78f }, card_w - 6, tint, title );
        if( !installed.empty() || chosen ) {
            picture( chosen ? choices[selected].type : installed, chosen ? choices[selected].variant : "",
                     { x, y + .64f * f }, card_w * .78f, card_h - 1.9f * f );
        } else if( available ) {
            const float mid = y + .6f * f;
            draw->AddLine( { x - f * .48f, mid }, { x + f * .48f, mid }, tint, 2 );
            draw->AddLine( { x, mid - f * .48f }, { x, mid + f * .48f }, tint, 2 );
        } else {
            centered( { x, y + .6f * f }, card_w, style::muted, text( "Empty", "空" ) );
        }
        if( ImGui::IsItemHovered() && !ImGui::IsPopupOpen( "##items" ) ) {
            const auto description = !installed.empty() ? item::nname( itype_id( installed ) ) :
                                     chosen ? choices[selected].name : title;
            ImGui::SetTooltip( "%s", description.c_str() );
        }
        ImGui::SetNextWindowSizeConstraints( { 12 * f, 0 }, { std::max( 12 * f, .6f * w ), height * .75f } );
        if( ImGui::BeginPopup( "##items" ) ) {
            ImGui::TextColored( style::color( style::accent ), "%s  /  %s", title.c_str(),
                                installed.empty() ? text( "Inventory", "背包配件" ) : text( "Installed", "已安装" ) );
            ImGui::Separator();
            if( !installed.empty() ) {
                ImGui::TextUnformatted( item::nname( itype_id( installed ) ).c_str() );
            } else if( !available ) {
                ImGui::TextDisabled( "%s", text( "No compatible parts available.", "背包中没有可安装的配件" ) );
            } else {
                for( size_t k = 0; k < choices.size(); ++k ) {
                    const auto &part = choices[k];
                    if( part.mount != key ) {
                        continue;
                    }
                    ImGui::PushID( static_cast<int>( k ) );
                    const auto start = ImGui::GetCursorScreenPos();
                    const float row_width = std::max( f * 11, ImGui::CalcTextSize( part.name.c_str() ).x + 3 * f );
                    if( ImGui::Selectable( "##part", chosen && selected == static_cast<int>( k ),
                                           0, { row_width, f * 1.6f } ) ) {
                        selected = k;
                        mount = i;
                        method = 0;
                    }
                    ImGui::GetWindowDrawList()->AddText( { start.x + f * 2.4f, start.y + f * .23f },
                                                         style::text, part.name.c_str() );
                    picture( part.type, part.variant, { start.x + f, start.y + .7f * f }, f * 1.8f, f * 1.35f );
                    ImGui::PopID();
                }
                if( chosen && ImGui::MenuItem( text( "Clear selection", "取消选择" ) ) ) {
                    selected = mount = -1;
                }
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
    ImGui::SetCursorScreenPos( { a.x, a.y + canvas_h - 1 } );
    ImGui::Dummy( { 1, 1 } );
    ImGui::EndChild();
    ImGui::Separator();
    const auto footer = ImGui::GetCursorScreenPos();
    const float button_w = 6.5f * f;
    ImGui::BeginChild( "##install_details", { std::max( 1.f, width - button_w - f ), 2.25f * line },
                       false, ImGuiWindowFlags_NoBackground );
    if( selected >= 0 ) {
        const auto &part = choices[selected];
        ImGui::TextColored( style::color( style::heading ), "%s", part.name.c_str() );
        if( part.offer.permanent ) {
            ImGui::SameLine();
            ImGui::TextColored( style::color( style::danger ), "%s", text( "Permanent", "安装后不可拆卸" ) );
        }
        const char *methods[] = { text( "No kit", "直接安装" ), text( "Repair kit", "维修包" ),
                                  text( "Advanced kit", "高级维修包" ) };
        if( part.offer.chance[1] >= 0 || part.offer.chance[2] >= 0 ) {
            ImGui::SetNextItemWidth( f * 9 );
            if( ImGui::BeginCombo( "##method", methods[method] ) ) {
                for( int i = 0; i < realtime::gunmod_offer::methods; ++i ) {
                    if( part.offer.chance[i] >= 0 && ImGui::Selectable( methods[i], method == i ) ) {
                        method = i;
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
        }
        ImGui::Text( text( "Success %d%%    Damage risk %d%%", "成功率 %d%%    损坏风险 %d%%" ),
                     part.offer.chance[method], part.offer.risk[method] );
    } else {
        ImGui::TextColored( style::color( style::heading ), "%s", text( "Select a slot", "选择配件槽" ) );
        ImGui::TextDisabled( "%s", text( "Click + to choose a compatible part from your inventory.",
                                         "点击带 + 的格子，从背包选择适用配件。" ) );
    }
    ImGui::EndChild();
    ImGui::SetCursorScreenPos( { footer.x + width - button_w, footer.y + .22f * line } );
    ImGui::BeginDisabled( busy || selected < 0 );
    ImGui::PushStyleColor( ImGuiCol_Button, style::accent );
    ImGui::PushStyleColor( ImGuiCol_ButtonHovered, style::heading );
    ImGui::PushStyleColor( ImGuiCol_Text, style::background );
    const bool done = ImGui::Button( text( "Done", "完成" ), { button_w, line * 1.48f } );
    ImGui::PopStyleColor( 3 );
    ImGui::EndDisabled();
    if( done ) {
        active = false;
    }
    return done;
}
#endif
