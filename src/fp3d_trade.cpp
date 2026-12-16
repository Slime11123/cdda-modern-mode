#include "fp3d_ui_language.h"
#include "fp3d_survival_style.h"
#include "fp3d_trade.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <utility>
#include <limits>
#include <set>
#include "json.h"
#include "flexbuffer_json.h"
#include "catacharset.h"
#include "cata_utility.h"
#include "fp3d_compositor.h"
#include "fp3d_input.h"
#include "fp3d_materials.h"
#include "fp3d_snapshot.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "imgui/imgui_stdlib.h"
#include "item.h"
#include "itype.h"
#include "item_category.h"
#include "npc.h"
#include "npctrade.h"
#include "options.h"
#include "output.h"
#include "scoped_rng.h"
#include "units.h"

namespace fp3d_trade
{
namespace
{
const ImVec4 gold = fp3d_survival_style::color( fp3d_survival_style::heading );
}

void window::set_font_scale() const
{
    // This ImGui version multiplies a window's scale by its immediate parent.
    // Compensate at every nesting level so grids/popups use the chosen UI size.
    const ImGuiWindow *parent = ImGui::GetCurrentWindow()->ParentWindow;
    ImGui::SetWindowFontScale( font_multiplier / ( parent ? parent->FontWindowScale : 1.0f ) );
}

row row::capture( const item_location &loc, const std::string &group, const std::string &denial,
                  int available, int chosen, int price )
{
    row result;
    result.location = loc;
    const item &object = *loc;
    result.name = remove_color_tags( object.tname() );
    result.group = remove_color_tags( group );
    result.denial = remove_color_tags( denial );
    result.type = object.typeId().str();
    result.variant = object.has_itype_variant() ? object.itype_variant().id : "";
    result.icon = result.type + ":" + result.variant;
    result.available = available;
    result.chosen = chosen;
    result.price = price;
    result.category = object.is_gun() || object.is_melee() ? 1 : object.is_ammo() ? 2 :
                      object.is_medication() ? 4 : object.is_food() ? 3 : object.is_container() ? 6 :
                      object.is_armor() ? 5 : object.is_tool() ? 7 : 8;
    result.where = remove_color_tags( loc.describe() );
    result.grams = units::to_gram( object.weight() );
    result.ml = units::to_milliliter( object.volume() );
    return result;
}

void offer::write( JsonOut &out ) const
{
    out.start_object();
    out.member( "name", name );
    out.member( "values", values );
    out.member( "balance", balance );
    out.member( "bank", bank );
    out.member( "banking", banking );
    out.member( "free", free );
    out.member( "acceptable", acceptable );
    out.member( "valid", valid );
    out.member( "confirmation", confirmation );
    out.member( "items" );
    out.start_array();
    for( size_t i = 0; i < sides.size(); ++i ) {
        for( const row &entry : sides[i] ) {
            out.start_array();
            out.write( i );
            out.write( entry.token );
            out.write( entry.name );
            out.write( entry.group );
            out.write( entry.denial );
            out.write( entry.type );
            out.write( entry.variant );
            out.write( entry.where );
            out.write( entry.available );
            out.write( entry.chosen );
            out.write( entry.price );
            out.write( entry.category );
            out.write( entry.grams );
            out.write( entry.ml );
            out.end_array();
        }
    }
    out.end_array();
    out.end_object();
}

bool offer::read( const JsonObject &obj )
{
    name = obj.get_string( "name" );
    if( !obj.read( "values", values ) ) {
        return false;
    }
    balance = obj.get_int( "balance" );
    if( balance == std::numeric_limits<int>::min() ) {
        return false;
    }
    bank = obj.get_int( "bank" );
    banking = obj.get_bool( "banking" );
    free = obj.get_bool( "free" );
    acceptable = obj.get_bool( "acceptable" );
    valid = obj.get_bool( "valid" );
    confirmation = obj.get_string( "confirmation" );
    sides = {};
    std::set<int> seen;
    for( const JsonArray fields : obj.get_array( "items" ) ) {
        if( fields.size() != 14 || seen.size() >= 4096 ) {
            return false;
        }
        const int side = fields.get_int( 0 );
        row entry;
        entry.token = fields.get_int( 1 );
        entry.name = fields.get_string( 2 );
        entry.group = fields.get_string( 3 );
        entry.denial = fields.get_string( 4 );
        entry.type = fields.get_string( 5 );
        entry.variant = fields.get_string( 6 );
        entry.where = fields.get_string( 7 );
        entry.icon = entry.type + ":" + entry.variant;
        entry.available = fields.get_int( 8 );
        entry.chosen = fields.get_int( 9 );
        entry.price = fields.get_int( 10 );
        entry.category = fields.get_int( 11 );
        entry.grams = fields.get_int( 12 );
        entry.ml = fields.get_int( 13 );
        if( side < 0 || side > 1 || entry.token <= 0 || !seen.insert( entry.token ).second ||
            entry.available < 1 || entry.chosen < 0 || entry.chosen > entry.available ||
            entry.category < 1 || entry.category > 8 ) {
            return false;
        }
        sides[side].push_back( std::move( entry ) );
    }
    return true;
}

void window::apply_offer( offer data )
{
    rows = std::move( data.sides );
    remote = std::move( data );
    filter_dirty.fill( true );
    message = remove_color_tags( remote.confirmation );
    offer_valid = remote.valid;
    open_confirmation = !message.empty();
    pending = action::none;
}

choice window::take_choice()
{
    return { std::exchange( pending, action::none ), pending_token, pending_quantity };
}

window::window( trade_ui &trade, int scale_percent ) :
    window( scale_percent )
{
    this->trade = &trade;
    refresh();
}

window::window( int scale_percent ) :
    cataimgui::window( "NPC trade", ImGuiWindowFlags_NoTitleBar |
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ),
    scale( scale_percent / 100.0f ),
    restore_no_mouse( ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NoMouse ),
    background( fp3d_compositor::copy_view() )
{
    force_to_back = true;
    use_default_theme = false;
    window_flags &= ~ImGuiWindowFlags_NoBringToFrontOnFocus;
    ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    fp3d_input::world_gestures().cancel();
    fp3d_compositor::set_input_context( "NPC_TRADE_MOUSE" );
}

window::~window()
{
    if( restore_no_mouse ) { ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouse; }
    fp3d_input::world_gestures().cancel();
}

void window::refresh()
{
    scoped_rng_restore restore_rng;
    for( size_t side = 0; side < rows.size(); ++side ) {
        rows[side].clear();
        for( const inventory_entry *entry : trade->_panes[side]->trade_entries() ) {
            const auto loc = entry->any_item();
            if( !loc ) { continue; }
            rows[side].push_back( row::capture( loc, entry->get_category_ptr()->name_header(),
                                   entry->denial.value_or( "" ), static_cast<int>( entry->get_available_count() ),
                                   static_cast<int>( entry->chosen_count ), npc_trading::trading_price(
                                       *trade->_parties[1 - side], *trade->_parties[side], { loc, 1 } ) ) );
        }
        std::stable_sort( rows[side].begin(), rows[side].end(), []( const row &a, const row &b ) {
            return a.group != b.group ? a.group < b.group : a.name < b.name;
        } );
        filter_dirty[side] = true;
    }
}

void window::filter( size_t side )
{
    if( !filter_dirty[side] ) { return; }
    filtered[side].clear();
    for( size_t i = 0; i < rows[side].size(); ++i ) {
        const row &entry = rows[side][i];
        if( ( category[side] && entry.category != category[side] ) ||
            ( !search[side].empty() && !lcmatch( entry.name, search[side] ) ) ||
            ( selected_only[side] && !entry.chosen ) ) { continue; }
        if( filtered[side].empty() || filtered[side].back().name != entry.group ) {
            filtered[side].push_back( { entry.group, {} } );
        }
        filtered[side].back().entries.push_back( i );
    }
    filter_dirty[side] = false;
}

void window::handle_action( const std::string &action_name )
{
    if( action_name == "QUIT" && message.empty() && !ImGui::GetIO().WantTextInput &&
        !ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopupId ) ) { pending = action::cancel; }
}

std::optional<trade_ui::trade_result_t> window::process_action()
{
    // Bank warnings can open a live popup. Its simulation steps own their RNG draws.
    if( pending == action::bank && !get_option<bool>( "CAPITALISM" ) ) {
        pending = action::none;
        trade->bank_balance();
        return std::nullopt;
    }
    scoped_rng_restore restore_rng;
    switch( std::exchange( pending, action::none ) ) {
        case action::none:
            break;
        case action::quantity:
            trade->_cpane = pending_side;
            trade->_panes[pending_side]->set_trade_count( pending_item, std::max( 0, pending_quantity ) );
            refresh();
            break;
        case action::balance:
            trade->_cpane = pending_side;
            for( inventory_entry *entry : trade->_panes[pending_side]->trade_entries() ) {
                if( entry->any_item() == pending_item ) {
                    trade->autobalance( *entry );
                    break;
                }
            }
            refresh();
            break;
        case action::clear:
            for( size_t side = 0; side < rows.size(); ++side ) {
                trade->_cpane = side;
                for( const auto &entry : rows[side] ) {
                    if( entry.chosen ) { trade->_panes[side]->set_trade_count( entry.location, 0 ); }
                }
            }
            refresh();
            break;
        case action::bank:
            trade->bank_balance();
            break;
        case action::confirm: {
            const auto check = trade->_trade_confirmation();
            offer_valid = check.first;
            message = remove_color_tags( check.second );
            open_confirmation = true;
            break;
        }
        case action::accept: {
            // Recheck native credit/capacity rules at the final confirmation.
            const auto check = trade->_trade_confirmation();
            if( check.first ) { return trade->_result( true ); }
            offer_valid = false;
            message = remove_color_tags( check.second );
            open_confirmation = true;
            break;
        }
        case action::cancel:
            return trade->_result( false );
    }
    return std::nullopt;
}

cataimgui::bounds window::get_bounds()
{
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    return { size.x * .025f, size.y * .035f, size.x * .95f, size.y * .93f };
}

void window::draw()
{
    ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    const bool modern_2d = fp3d_compositor::controls() == fp3d_input::mode::modern_2d;
    if( background ) {
        ImGui::GetBackgroundDrawList()->AddImage( ( ImTextureID )( intptr_t )background.get(),
                ImVec2( 0, 0 ), ImGui::GetIO().DisplaySize,
                ImVec2( 0, modern_2d ? 0 : 1 ), ImVec2( 1, modern_2d ? 1 : 0 ) );
    }
    const fp3d_survival_style::scoped_theme theme( fp3d_compositor::view_3d() ? .95f : 1.f );
    ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 16 * scale, 12 * scale ) );
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2( 8 * scale, 6 * scale ) );
    ImGui::PushStyleVar( ImGuiStyleVar_FrameRounding, 4 * scale );
    ImFont *font = cataimgui::survival_font( std::lround( scale * 100 ) );
    font_multiplier = font ? 1.f : scale;
    if( font ) {
        ImGui::PushFont( font );
    }
    cataimgui::window::draw();
    if( font ) {
        ImGui::PopFont();
    }
    ImGui::PopStyleVar( 3 );
}

void window::quantity( size_t side, const row &entry, int count )
{
    pending = action::quantity;
    pending_side = side;
    pending_item = entry.location;
    pending_token = entry.token;
    pending_quantity = std::clamp( count, 0, entry.available );
}

void window::card( size_t side, const row &entry, bool compact )
{
    if( trade ) {
        ImGui::PushID( static_cast<const void *>( entry.location.get_item() ) );
    } else {
        ImGui::PushID( entry.token );
    }
    const bool enabled = entry.denial.empty();
    if( ImGui::InvisibleButton( "##item", ImVec2( 96 * scale, ( compact ? 100 : 110 ) * scale ) ) ) {
        focused[side] = entry.location;
        focused_token[side] = entry.token;
        if( enabled ) { quantity( side, entry, entry.chosen ? 0 : 1 ); }
    }
    if( !ImGui::IsItemVisible() ) {
        ImGui::PopID();
        return;
    }
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    auto *draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled( min, max, entry.chosen ? fp3d_survival_style::selected :
                         ImGui::IsItemHovered() ? fp3d_survival_style::hover : fp3d_survival_style::item, 3 );
    draw->AddRect( min, max, entry.chosen || ( trade ? focused[side] == entry.location : focused_token[side] == entry.token ) ?
                   fp3d_survival_style::accent : fp3d_survival_style::panel, 3 );
    auto icon = icons.find( entry.icon );
    if( icon == icons.end() ) {
        scoped_rng_restore restore_rng;
        fp3d_snapshot::sprite image;
        image.kind = fp3d_snapshot::sprite_kind::held_item;
        image.id = entry.type;
        if( !entry.variant.empty() ) { image.variant = entry.variant; }
        icon = icons.emplace( entry.icon, fp3d_materials::item_icon( image ) ).first;
    }
    if( icon != icons.end() && icon->second ) {
        draw->AddImage( ( ImTextureID )( intptr_t )icon->second.get(),
                        ImVec2( min.x + 24 * scale, min.y + 4 * scale ),
                        ImVec2( min.x + 72 * scale, min.y + 52 * scale ), ImVec2( 0, 0 ), ImVec2( 1, 1 ),
                        enabled ? IM_COL32_WHITE : ( fp3d_survival_style::text & 0x00FFFFFFu ) |
                        ( 150u << IM_COL32_A_SHIFT ) );
    }
    const ImU32 color = ImGui::GetColorU32( enabled ? ImGuiCol_Text : ImGuiCol_TextDisabled );
    const ImVec4 clip( min.x + 4 * scale, min.y, max.x - 4 * scale, max.y );
    draw->AddText( ImGui::GetFont(), ImGui::GetFontSize(), ImVec2( min.x + 4 * scale, min.y + ( compact ? 50 : 56 ) * scale ),
                   color, entry.name.c_str(), nullptr, 0, &clip );
    const std::string price = format_money( entry.price );
    draw->AddText( ImGui::GetFont(), ImGui::GetFontSize(), ImVec2( min.x + 4 * scale, min.y + ( compact ? 76 : 82 ) * scale ),
                   ImGui::GetColorU32( enabled ? gold : ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) ),
                   price.c_str(), nullptr, 0, &clip );
    const std::string amount = std::to_string( entry.chosen ) + "/" + std::to_string( entry.available );
    draw->AddText( ImVec2( min.x + 3 * scale, min.y + 2 * scale ), color, amount.c_str() );
    if( ImGui::IsItemHovered() ) {
        ImGui::BeginTooltip();
        set_font_scale();
        ImGui::TextWrapped( "%s", entry.name.c_str() );
        ImGui::Text( fp3d_ui::text( "Unit price %s · Selected %d / %d", "单价 %s · 已选 %d / %d" ), price.c_str(), entry.chosen, entry.available );
        ImGui::Text( "%.2f kg / %.2f L", entry.grams / 1000.0f,
                     entry.ml / 1000.0f );
        ImGui::TextWrapped( fp3d_ui::text( "Location: %s", "位置：%s" ), entry.where.c_str() );
        if( !enabled ) { ImGui::TextColored( gold, "%s", entry.denial.c_str() ); }
        ImGui::EndTooltip();
    }
    ImGui::PopID();
}

void window::pane( size_t side, float width, float height )
{
    const bool compact = height < 530 * scale;
    ImGui::PushID( static_cast<int>( side ) );
    ImGui::BeginChild( fp3d_ui::text( "Trade Inventory", "交易背包" ), ImVec2( width, height ), true,
                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse );
    set_font_scale();
    if( reset_scroll ) { ImGui::SetScrollY( 0 ); }
    const auto name = side == trade_ui::_you ? fp3d_ui::text( "Your Items / Sell", "你的物品 / 出售" ) :
                      remove_color_tags( trade ? trade->_parties[side]->get_name() : remote.name ) + fp3d_ui::text( " / Buy", " / 购入" );
    ImGui::TextColored( gold, "%s", name.c_str() );
    ImGui::SetNextItemWidth( -1 );
    if( ImGui::InputTextWithHint( "##search", fp3d_ui::text( "Search items…", "搜索物品…" ), &search[side] ) ) {
        filter_dirty[side] = true;
        reset_scroll = true;
    }
    ImGui::SetNextItemWidth( std::max( 100 * scale, ImGui::GetContentRegionAvail().x - 140 * scale ) );
    const std::array<const char *, 9> categories = { fp3d_ui::text( "All", "全部" ), fp3d_ui::text( "Weapons", "武器" ), fp3d_ui::text( "Ammo", "弹药" ), fp3d_ui::text( "Food", "食品" ), fp3d_ui::text( "Medical", "医疗" ), fp3d_ui::text( "Clothing", "衣物" ), fp3d_ui::text( "Bags & Containers", "背包/容器" ), fp3d_ui::text( "Tools", "工具" ), fp3d_ui::text( "Other", "其它" ) };
    if( ImGui::BeginCombo( "##category", categories[category[side]] ) ) {
        set_font_scale();
        for( size_t i = 0; i < categories.size(); ++i ) {
            if( ImGui::Selectable( categories[i], category[side] == static_cast<int>( i ) ) ) {
                category[side] = i;
                filter_dirty[side] = true;
                reset_scroll = true;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if( ImGui::Checkbox( fp3d_ui::text( "Selected Only", "仅看已选" ), &selected_only[side] ) ) {
        filter_dirty[side] = true;
        reset_scroll = true;
    }
    // Independent grid scrolling keeps both the filters and quantity controls visible.
    ImGui::BeginChild( fp3d_ui::text( "Item Grid", "物品网格" ), ImVec2( 0, -( compact ? 80 : 130 ) * scale ), true );
    set_font_scale();
    if( reset_scroll ) { ImGui::SetScrollY( 0 ); }
    filter( side );
    const int columns = std::max( 1, static_cast<int>( ( ImGui::GetContentRegionAvail().x + 8 * scale ) / ( 104 * scale ) ) );
    for( const group &section : filtered[side] ) {
        if( !compact ) {
            ImGui::TextColored( gold, "%s", section.name.c_str() );
            ImGui::Separator();
        }
        // Clip entire grid rows: off-screen items do no formatting, hit-testing,
        // icon loading or drawing. Explicit row height also handles small groups.
        ImGuiListClipper clipper;
        clipper.Begin( ( section.entries.size() + columns - 1 ) / columns,
                       ( compact ? 100 : 110 ) * scale + ImGui::GetStyle().ItemSpacing.y );
        while( clipper.Step() ) {
            for( int line = clipper.DisplayStart; line < clipper.DisplayEnd; ++line ) {
                for( int column = 0; column < columns; ++column ) {
                    const size_t index = line * columns + column;
                    if( index >= section.entries.size() ) { break; }
                    if( column ) { ImGui::SameLine(); }
                    card( side, rows[side][section.entries[index]], compact );
                }
            }
        }
    }
    if( filtered[side].empty() ) { ImGui::TextDisabled( fp3d_ui::text( "No matching items", "没有匹配物品" ) ); }
    ImGui::EndChild();
    ImGui::BeginChild( fp3d_ui::text( "Quantity Controls", "数量操作" ), ImVec2( 0, 0 ), false,
                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse );
    set_font_scale();
    const auto current = std::find_if( rows[side].begin(), rows[side].end(), [&]( const row & entry ) {
        return trade ? entry.location == focused[side] : entry.token == focused_token[side];
    } );
    if( current != rows[side].end() ) {
        const row &entry = *current;
        if( !compact ) {
            ImGui::BeginChild( fp3d_ui::text( "Current Item", "当前物品" ), ImVec2( 0, 36 * scale ), false );
            set_font_scale();
            ImGui::TextWrapped( "%s", entry.name.c_str() );
            ImGui::EndChild();
        }
        ImGui::BeginDisabled( !entry.denial.empty() );
        int count = entry.chosen;
        const std::string count_format = fp3d_ui::text( "Selected %d / ", "已选 %d / " ) + std::to_string( entry.available );
        ImGui::SetNextItemWidth( -1 );
        if( ImGui::SliderInt( "##quantity", &count, 0, entry.available, count_format.c_str(), ImGuiSliderFlags_AlwaysClamp ) ) {
            quantity( side, entry, count );
        }
        const float button_width = ( ImGui::GetContentRegionAvail().x - 4 * 8 * scale ) / 5;
        if( ImGui::Button( "<##minus", ImVec2( button_width, 30 * scale ) ) ) { quantity( side, entry, entry.chosen - 1 ); }
        ImGui::SameLine();
        if( ImGui::Button( ">##plus", ImVec2( button_width, 30 * scale ) ) ) { quantity( side, entry, entry.chosen + 1 ); }
        ImGui::SameLine();
        if( ImGui::Button( fp3d_ui::text( "All", "全部" ), ImVec2( button_width, 30 * scale ) ) ) { quantity( side, entry, entry.available ); }
        ImGui::SameLine();
        if( ImGui::Button( fp3d_ui::text( "Balance Trade", "配平" ), ImVec2( button_width, 30 * scale ) ) ) {
            pending = action::balance;
            pending_side = side;
            pending_item = entry.location;
            pending_token = entry.token;
        }
        ImGui::SameLine();
        if( ImGui::Button( fp3d_ui::text( "Remove", "移除" ), ImVec2( button_width, 30 * scale ) ) ) { quantity( side, entry, 0 ); }
        ImGui::EndDisabled();
        if( !entry.denial.empty() ) {
            ImGui::PushTextWrapPos( 0 );
            ImGui::TextColored( gold, "%s", entry.denial.c_str() );
            ImGui::PopTextWrapPos();
        }
    } else {
        ImGui::TextDisabled( fp3d_ui::text( "Click an item to add it to the trade.", "点击物品加入交易" ) );
        ImGui::TextDisabled( fp3d_ui::text( "Adjust the quantity here or select all.", "在这里增减数量或选择全部" ) );
    }
    ImGui::EndChild();
    ImGui::EndChild();
    ImGui::PopID();
}

void window::draw_controls()
{
    set_font_scale();
    if( reset_scroll ) { ImGui::SetScrollY( 0 ); }
    ImGui::BeginDisabled( !message.empty() );
    ImGui::TextColored( gold, "%s", remove_color_tags( trade ? trade->_title : _( "Trade" ) ).c_str() );
    ImGui::SameLine( ImGui::GetWindowWidth() - 116 * scale );
    if( ImGui::Button( fp3d_ui::text( "Return to Conversation", "返回对话" ), ImVec2( 100 * scale, 30 * scale ) ) ) { pending = action::cancel; }
    if( ImGui::GetIO().DisplaySize.y >= 750 * scale ) {
        ImGui::TextDisabled( fp3d_ui::text( "Click to add or remove · Adjust quantities below · Scroll to browse", "单击加入 / 移除 · 下方调整数量 · 滚轮浏览" ) );
    }
    ImGui::Separator();
    const float height = std::max( 100.0f, ImGui::GetContentRegionAvail().y - 70 * scale );
    const float width = ( ImGui::GetContentRegionAvail().x - 8 * scale ) * .5f;
    pane( trade_ui::_you, width, height );
    ImGui::SameLine();
    pane( trade_ui::_trader, 0, height );
    reset_scroll = false;
    const npc *trader = trade ? trade->_parties[trade_ui::_trader]->as_npc() : nullptr;
    const int amount = trade ? trade->_balance : remote.balance;
    const bool free_exchange = trader ? trader->will_exchange_items_freely() : remote.free;
    const bool acceptable = trader ? npc_trading::npc_will_accept_trade( *trader, amount ) : remote.acceptable;
    ImGui::Text( fp3d_ui::text( "Buy %s    Sell %s", "购入 %s    出售 %s" ), format_money( trade ? trade->_trade_values[trade_ui::_trader] : remote.values[trade_ui::_trader] ).c_str(),
                 format_money( trade ? trade->_trade_values[trade_ui::_you] : remote.values[trade_ui::_you] ).c_str() );

    const auto balance = free_exchange ? fp3d_ui::text( "Free Exchange", "自由交换" ) :
                         std::string( amount >= 0 ? fp3d_ui::text( "They owe you ", "对方欠你 " ) : fp3d_ui::text( "You need to cover ", "你需补足 " ) ) + format_money( std::abs( amount ) );
    ImGui::SameLine();
    ImGui::TextColored( acceptable ? gold : fp3d_survival_style::color( fp3d_survival_style::warning ),
                        "%s", balance.c_str() );
    if( ImGui::Button( fp3d_ui::text( "Clear Selection", "清空选择" ), ImVec2( 120 * scale, 34 * scale ) ) ) { pending = action::clear; }
    if( trade ? get_option<bool>( "CAPITALISM" ) : remote.banking ) {
        ImGui::SameLine();
        if( ImGui::Button( fp3d_ui::text( "Settle Through Bank", "银行结算" ), ImVec2( 120 * scale, 34 * scale ) ) ) { pending = action::bank; }
        ImGui::SameLine();
        ImGui::Text( fp3d_ui::text( "Balance %s", "余额 %s" ), format_money( trade ? trade->_bank : remote.bank ).c_str() );
    }
    ImGui::SameLine( ImGui::GetWindowWidth() - 156 * scale );
    if( ImGui::Button( fp3d_ui::text( "Confirm Trade", "确认交易" ), ImVec2( 140 * scale, 34 * scale ) ) ) { pending = action::confirm; }
    ImGui::EndDisabled();
    if( open_confirmation ) {
        ImGui::OpenPopup( fp3d_ui::text( "Trade Confirmation", "交易确认" ) );
        open_confirmation = false;
    }
    ImGui::SetNextWindowPos( ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2( .5f, .5f ) );
    ImGui::SetNextWindowSize( ImVec2( std::min( 560 * scale, ImGui::GetIO().DisplaySize.x * .85f ), 0 ), ImGuiCond_Appearing );
    if( ImGui::BeginPopupModal( fp3d_ui::text( "Trade Confirmation", "交易确认" ), nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
        set_font_scale();
        ImGui::TextWrapped( "%s", message.c_str() );
        ImGui::Separator();
        if( offer_valid ) {
            if( ImGui::Button( fp3d_ui::text( "Complete Trade", "完成交易" ), ImVec2( 130 * scale, 36 * scale ) ) ) {
                pending = action::accept;
                message.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
        }
        if( ImGui::Button( fp3d_ui::text( "Back to Edit", "返回调整" ), ImVec2( 130 * scale, 36 * scale ) ) || ImGui::IsKeyPressed( ImGuiKey_Escape ) ) {
            message.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}
}
#endif
