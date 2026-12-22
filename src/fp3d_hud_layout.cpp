#include "fp3d_hud_layout.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>
#include <string_view>

#include "cata_utility.h"
#include "catacharset.h"
#include "output.h"
#include "fp3d_ui_language.h"
#include "json.h"
#include "json_loader.h"
#include "path_info.h"
#include "options.h"

namespace fp3d_hud_layout
{

std::vector<fp3d_hud::data::message_entry> inspection_rows(
    const std::vector<fp3d_hud::data::message_entry> &details, int columns, int max_rows )
{
    std::vector<fp3d_hud::data::message_entry> rows;
    if( columns < 1 || max_rows < 1 ) {
        return rows;
    }
    std::vector<size_t> starts;
    for( const auto &detail : details ) {
        const size_t first = rows.size();
        for( auto &line : foldstring( remove_color_tags( detail.text ), columns ) ) {
            if( !line.empty() ) {
                rows.push_back( { std::move( line ), detail.color } );
            }
        }
        if( rows.size() != first ) {
            starts.push_back( first );
        }
    }
    if( rows.size() <= static_cast<size_t>( max_rows ) ) {
        return rows;
    }
    // The final two fields are movement cost and light. A long translated
    // lighting label must not consume both slots and displace movement cost.
    const size_t budget = static_cast<size_t>( max_rows );
    const size_t tail = std::min<size_t>( { 2, starts.size() - 1, budget - 1 } );
    size_t written = 0;
    const auto append = [&]( size_t first, size_t end, size_t reserve ) {
        while( first < end && written < budget - reserve ) {
            if( first != written ) {
                rows[written] = std::move( rows[first] );
            }
            ++first;
            ++written;
        }
        if( first < end ) {
            auto &text = rows[written - 1].text;
            text = utf8_wrapper( text ).substr_display( 0, columns - 1 ).str() + "…";
        }
    };
    const size_t first_tail = starts.size() - tail;
    starts.push_back( rows.size() );
    append( 0, starts[first_tail], tail );
    for( size_t i = first_tail; i + 1 < starts.size(); ++i ) {
        append( starts[i], starts[i + 1], starts.size() - i - 2 );
    }
    rows.resize( written );
    return rows;
}

namespace
{
struct name {
    const char *id;
    const char *english;
    const char *chinese;
};
constexpr std::array<name, panel_count> names = {{
        { "minimap", "Minimap", "小地图" },
        { "health", "Body HP", "身体血量" },
        { "effects", "Status Effects", "状态效果" },
        { "compass", "Compass", "指南针" },
        { "time", "Time and Temperature", "时间与温度" },
        { "mission", "Mission Target", "任务目标" },
        { "status", "Survival Status", "生存状态" },
        { "log", "Message Log", "消息日志" },
        { "hotbar", "Hotbar", "快捷栏" },
        { "held", "Held Item", "手持物品" },
        { "target", "Target Info", "观察信息" },
        { "activity", "Activity Progress", "行动进度" },
        { "vehicle", "Driving Info", "驾驶信息" },
        { "chat", "Multiplayer Chat", "联机聊天" },
        { "latency", "Network Latency", "网络延迟" },
        { "interaction", "Interaction Hint", "交互提示" },
        { "attack_mode", "Attack Mode", "攻击模式" },
        { "player_marker", "Other Player Markers", "其他玩家标志" }
    }};
constexpr std::array<const char *, panel_count> scale_options = {{
    "FP3D_HUD_MAP_SCALE", "FP3D_HUD_BODY_SCALE", "FP3D_HUD_EFFECTS_SCALE",
    "FP3D_HUD_COMPASS_SCALE", "FP3D_HUD_TIME_SCALE", "FP3D_HUD_MISSION_SCALE",
    "FP3D_HUD_STATUS_SCALE", "FP3D_HUD_LOG_SCALE", "FP3D_HUD_HOTBAR_SCALE",
    "FP3D_HUD_HOTBAR_SCALE", "FP3D_HUD_TARGET_SCALE", "FP3D_HUD_ACTIVITY_SCALE",
    "FP3D_HUD_VEHICLE_SCALE", nullptr, nullptr, nullptr, nullptr, nullptr
}};
bool valid_scale( int percent )
{
    return percent >= 25 && percent <= 200 && percent % 25 == 0;
}
std::string path()
{
    return PATH_INFO::config_dir() + "fp3d_hud_layout.json";
}
std::string cached_path;
layout cache;
} // namespace

const char *label( panel id )
{
    const auto &entry = names[static_cast<int>( id )];
    return fp3d_ui::text( entry.english, entry.chinese );
}

std::optional<panel> panel_for_scale_option( const char *option )
{
    for( int i = 0; i < panel_count; ++i ) {
        if( scale_options[i] && std::string_view( scale_options[i] ) == option ) {
            return static_cast<panel>( i );
        }
    }
    return std::nullopt;
}

int layout::scale( panel id ) const
{
    const int i = static_cast<int>( id );
    return sizes[i] ? sizes[i] : scale_options[i] ? get_option<int>( scale_options[i] ) : 100;
}

void layout::set_scale( panel id, int percent )
{
    if( percent == 0 || valid_scale( percent ) ) {
        sizes[static_cast<int>( id )] = percent;
    }
}

const widget *widget_at( const preview &canvas, int x, int y )
{
    for( auto it = canvas.widgets.rbegin(); it != canvas.widgets.rend(); ++it ) {
        if( it->bounds.contains( x, y ) ) {
            return &*it;
        }
    }
    return nullptr;
}

bool rect::contains( int px, int py ) const
{
    return px >= x && py >= y && px < x + w && py < y + h;
}

bool layout::custom( panel id ) const
{
    return movable( id ) && positions[static_cast<int>( id )].has_value();
}

rect layout::place( panel id, rect fallback, rect area ) const
{
    if( custom( id ) ) {
        const auto &value = positions[static_cast<int>( id )];
        fallback.x = area.x + static_cast<int>( std::lround( value->x *
                     std::max( 0, area.w - fallback.w ) ) );
        fallback.y = area.y + static_cast<int>( std::lround( value->y *
                     std::max( 0, area.h - fallback.h ) ) );
    }
    return fallback;
}

void layout::move( panel id, rect box, rect area, int x, int y )
{
    if( !movable( id ) ) {
        return;
    }
    const auto axis = []( int pixel, int start, int available ) {
        return available > 0 ? std::clamp( static_cast<float>( pixel - start ) / available,
                                           0.f, 1.f ) : 0.f;
    };
    positions[static_cast<int>( id )] = anchor{ axis( x, area.x, area.w - box.w ),
                                               axis( y, area.y, area.h - box.h ) };
}

void layout::write( std::ostream &stream ) const
{
    JsonOut out( stream );
    out.start_object();
    out.member( "version", 1 );
    out.member( "show_player_markers", show_player_markers );
    out.member( "positions" );
    out.start_array();
    for( int i = 0; i < panel_count; ++i ) {
        if( custom( static_cast<panel>( i ) ) ) {
            out.start_array();
            out.write( names[i].id );
            out.write( positions[i]->x );
            out.write( positions[i]->y );
            out.end_array();
        }
    }
    out.end_array();
    out.member( "sizes" );
    out.start_array();
    for( int i = 0; i < panel_count; ++i ) {
        if( sizes[i] ) {
            out.start_array();
            out.write( names[i].id );
            out.write( sizes[i] );
            out.end_array();
        }
    }
    out.end_array();
    out.end_object();
}

bool layout::read( std::istream &stream )
{
    try {
        const std::string data( ( std::istreambuf_iterator<char>( stream ) ), {} );
        const auto object = json_loader::from_string( data ).get_object();
        if( object.get_int( "version" ) != 1 ) {
            object.allow_omitted_members();
            return false;
        }
        layout next;
        next.show_player_markers = object.get_bool( "show_player_markers", true );
        for( const JsonArray row : object.get_array( "positions" ) ) {
            if( row.size() != 3 ) {
                return false;
            }
            const auto id = row.get_string( 0 );
            const auto found = std::find_if( names.begin(), names.end(),
            [&]( const auto &entry ) { return id == entry.id; } );
            const float x = row.get_float( 1 );
            const float y = row.get_float( 2 );
            if( found != names.end() && movable( static_cast<panel>( found - names.begin() ) ) &&
                std::isfinite( x ) && std::isfinite( y ) &&
                x >= 0.f && x <= 1.f && y >= 0.f && y <= 1.f ) {
                next.positions[found - names.begin()] = anchor{ x, y };
            }
        }
        if( object.has_array( "sizes" ) ) {
            for( const JsonArray row : object.get_array( "sizes" ) ) {
                if( row.size() != 2 ) {
                    return false;
                }
                const auto id = row.get_string( 0 );
                const auto found = std::find_if( names.begin(), names.end(),
                [&]( const auto &entry ) { return id == entry.id; } );
                if( found != names.end() ) {
                    next.set_scale( static_cast<panel>( found - names.begin() ), row.get_int( 1 ) );
                }
            }
        }
        *this = next;
        return true;
    } catch( const std::exception & ) {
        return false;
    }
}

const layout &saved()
{
    const auto file = path();
    if( cached_path != file ) {
        cache = {};
        read_from_file_optional( file, []( std::istream &stream ) { cache.read( stream ); } );
        cached_path = file;
    }
    return cache;
}

bool save( const layout &draft )
{
    const auto file = path();
    if( !write_to_file( file, [&]( std::ostream &stream ) { draft.write( stream ); },
                       nullptr ) ) {
        return false;
    }
    cached_path = file;
    cache = draft;
    return true;
}
} // namespace fp3d_hud_layout
#endif
