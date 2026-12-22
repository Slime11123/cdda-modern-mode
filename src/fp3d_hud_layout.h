#pragma once

#include <array>
#include <iosfwd>
#include <optional>
#include <vector>
#include "fp3d_hud.h"

struct SDL_Texture;

namespace fp3d_hud_layout
{
enum class panel {
    minimap, health, effects, compass, time, mission, status, log, hotbar, held,
    target, activity, vehicle, chat, latency, interaction, attack_mode, player_marker, count
};
inline constexpr int panel_count = static_cast<int>( panel::count );

struct rect {
    int x, y, w, h;
    bool contains( int px, int py ) const;
};
struct anchor {
    float x, y;
};
inline bool movable( panel id )
{
    return id != panel::player_marker;
}
struct layout {
    bool show_player_markers = true;
    std::array<std::optional<anchor>, panel_count> positions{};
    std::array<int, panel_count> sizes{};
    int scale( panel id ) const;
    void set_scale( panel id, int percent );
    rect place( panel id, rect fallback, rect area ) const;
    void move( panel id, rect box, rect area, int x, int y );
    bool custom( panel id ) const;
    void write( std::ostream &stream ) const;
    bool read( std::istream &stream );
};
struct widget {
    panel id;
    rect bounds;
};
struct preview {
    SDL_Texture *texture;
    rect area;
    std::vector<widget> widgets;
};
const char *label( panel id );
std::optional<panel> panel_for_scale_option( const char *option );
const widget *widget_at( const preview &canvas, int x, int y );
const layout &saved();
bool save( const layout &draft );
preview render_preview( const layout &draft );
#if defined(TILES) && defined(ENABLE_FP3D)
std::vector<fp3d_hud::data::message_entry> inspection_rows(
    const std::vector<fp3d_hud::data::message_entry> &details, int columns, int max_rows );
#endif
}
